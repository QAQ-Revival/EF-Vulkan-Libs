VkResult VKAPI_CALL onCreateImage(VkDevice d,const VkImageCreateInfo *info,const VkAllocationCallbacks *a,VkImage *image) {
    auto r=api.CreateImage(d,info,a,image);
    if (r==VK_SUCCESS && d==active.load() && info->imageType==VK_IMAGE_TYPE_2D && info->arrayLayers==1 &&
        (info->usage&VK_IMAGE_USAGE_SAMPLED_BIT)) {
        std::unique_lock lock(rt->guard);
        rt->desc.images[*image]={info->extent.width,info->extent.height,info->mipLevels,ef::dxgi_format(info->format)};
    }
    return r;
}
VkResult VKAPI_CALL onCreateImageView(VkDevice d,const VkImageViewCreateInfo *info,const VkAllocationCallbacks *a,VkImageView *view) {
    auto r=api.CreateImageView(d,info,a,view);
    if (r==VK_SUCCESS && d==active.load() && info->viewType==VK_IMAGE_VIEW_TYPE_2D) {
        std::unique_lock lock(rt->guard);
        rt->desc.imageViews[*view]=info->image;
    }
    return r;
}
void VKAPI_CALL onDestroyImage(VkDevice d,VkImage img,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->desc.images.erase(img);}
    api.DestroyImage(d,img,a);
}
void VKAPI_CALL onDestroyImageView(VkDevice d,VkImageView v,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->desc.imageViews.erase(v);}
    api.DestroyImageView(d,v,a);
}
void VKAPI_CALL onCmdCopyBufferToImage(VkCommandBuffer cmd,VkBuffer buffer,VkImage image,VkImageLayout layout,
        u32 count,const VkBufferImageCopy *copies) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto found=rt->desc.images.find(image);
        if (found!=rt->desc.images.end() && found->second.format) {
            auto &im=found->second;
            for(u32 i=0;i<count;++i) {
                auto &c=copies[i];
                if (c.imageSubresource.mipLevel || c.imageOffset.x || c.imageOffset.y ||
                    (c.bufferRowLength && c.bufferRowLength!=im.width) ||
                    c.imageExtent.width!=im.width || c.imageExtent.height!=im.height) continue;
                auto size=std::min<size_t>(size_t(im.width)*im.height,ef::image_bytes(ef::image_format(im.format),im.width,im.height));
                auto data=mapped_bytes({buffer,c.bufferOffset},size);
                // EFMI hashes the top-level upload followed by the original
                // 2D description, in the compatibility format used by INIs.
                const u32 desc[]{im.width,im.height,im.mips,1,im.format,1,0,0,8,0,0};
                im.hash=(size && data.size()==size)?ef::crc32c(desc,sizeof(desc),ef::mapped_crc(data.data(),size)):0;
            }
        }
    }
    api.CmdCopyBufferToImage(cmd,buffer,image,layout,count,copies);
}
void VKAPI_CALL onCmdCopyBuffer(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,u32 count,const VkBufferCopy *copies) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto it=rt->buffers.find(dst);
        if (it!=rt->buffers.end() && it->second.index && it->second.size<=64ull*1024*1024) {
            auto &r=it->second;
            r.regions.clear();
            for(u32 i=0;i<count;++i) {
                const auto &c=copies[i];
                auto data=mapped_bytes({src,c.srcOffset},c.size);
                if (data.size()!=c.size || c.dstOffset>r.size || c.size>r.size-c.dstOffset) {
                    r.uploaded.clear();
                    continue;
                }
                if (r.uploaded.size()<r.size) r.uploaded.resize(r.size);
                ef::copy_mapped(r.uploaded.data()+c.dstOffset,data.data(),data.size());
            }
        }
    }
    api.CmdCopyBuffer(cmd,src,dst,count,copies);
}

void material_bindings(const State &state,const Layout &layout,ef::Input &input) {
    size_t seen=0;
    int srgb=-1,linear=-1;
    for(size_t i=0;i<layout.ps.t.size() && i<128;++i) {
        auto &r=layout.ps.t[i];
        if (r.type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && r.type!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) continue;
        u32 dynamicOffset=0;
        auto *entry=descriptor(state,r,dynamicOffset);
        if (!entry) continue;
        auto view=rt->desc.imageViews.find(entry->image.imageView);
        if (view==rt->desc.imageViews.end()) continue;
        auto im=rt->desc.images.find(view->second);
        if (im==rt->desc.images.end()) continue;
        input.imageHashes[i]=im->second.hash;
        if (r.set!=1 || seen++>=8) continue;
        auto format=im->second.format;
        if (!format || (im->second.width<=4 && im->second.height<=4)) continue;
        auto &roles=input.materials;
        if (format==83) {if(roles[2]<0) roles[2]=int(i);continue;}
        if (srgb<0 && (format==99 || format==72 || format==75 || format==78 || format==29 || format==91)) srgb=int(i);
        if (roles[0]<0) roles[0]=int(i);
        else if (format==98) {
            if (roles[1]<0) roles[1]=int(i);
            else if (linear<0) linear=int(i);
        }
    }
    if (input.materials[2]<0) input.materials[2]=linear;
    if (input.materials[0]>=0) {
        bool shadow=input.materials[1]<0;
        if (shadow && srgb>=0) input.materials[0]=srgb;
        auto filter=rt->scripts.value(shadow?"$\\rabbitfx\\rabbitfxshadow":"$\\rabbitfx\\rabbitfxmain");
        if (filter) input.pixelFilter=filter;
    }
}
