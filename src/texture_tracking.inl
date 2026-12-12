VkResult VKAPI_CALL onCreateImage(VkDevice d,const VkImageCreateInfo *info,const VkAllocationCallbacks *a,VkImage *image) {
    auto r=api.CreateImage(d,info,a,image);
    if (r==VK_SUCCESS && d==active.load() && info->imageType==VK_IMAGE_TYPE_2D &&
        (info->usage&(VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))) {
        std::unique_lock lock(rt->guard);
        rt->desc.images[*image]={info->extent.width,info->extent.height,info->mipLevels,ef::dxgi_format(info->format),0,++rt->nextResource};
    }
    return r;
}
VkResult VKAPI_CALL onCreateImageView(VkDevice d,const VkImageViewCreateInfo *info,const VkAllocationCallbacks *a,VkImageView *view) {
    auto r=api.CreateImageView(d,info,a,view);
    const auto &range=info->subresourceRange;
    if (r==VK_SUCCESS && d==active.load() && (info->viewType==VK_IMAGE_VIEW_TYPE_2D ||
        (info->viewType==VK_IMAGE_VIEW_TYPE_2D_ARRAY && (range.aspectMask&(VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT))))) {
        std::unique_lock lock(rt->guard);
        rt->desc.imageViews[*view]={info->image,ef::dxgi_format(info->format),range.baseMipLevel,
            ++rt->nextResource,range.baseArrayLayer,range.layerCount};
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
static void track_texture_upload(VkBuffer buffer,VkImage image,u32 count,const auto *copies) {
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
}
void VKAPI_CALL onCmdCopyBufferToImage(VkCommandBuffer cmd,VkBuffer buffer,VkImage image,VkImageLayout layout,
        u32 count,const VkBufferImageCopy *copies) {
    track_texture_upload(buffer,image,count,copies);
    api.CmdCopyBufferToImage(cmd,buffer,image,layout,count,copies);
}
void onCmdCopyBufferToImage2(PFN_vkCmdCopyBufferToImage2 next,VkCommandBuffer cmd,const VkCopyBufferToImageInfo2 *i) {
    track_texture_upload(i->srcBuffer,i->dstImage,i->regionCount,i->pRegions);
    next(cmd,i);
}
static void track_buffer_upload(VkBuffer src,VkBuffer dst,u32 count,const auto *copies) {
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
}
void VKAPI_CALL onCmdCopyBuffer(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,u32 count,const VkBufferCopy *copies) {
    track_buffer_upload(src,dst,count,copies);
    api.CmdCopyBuffer(cmd,src,dst,count,copies);
}
void onCmdCopyBuffer2(PFN_vkCmdCopyBuffer2 next,VkCommandBuffer cmd,const VkCopyBufferInfo2 *i) {
    track_buffer_upload(i->srcBuffer,i->dstBuffer,i->regionCount,i->pRegions);
    next(cmd,i);
}

void material_bindings(const State &state,Layout &layout,ef::Input &input) {
    auto &stage=layout.ps;
    input.pixelViews=u32(stage.t.size());
    std::array<u32,128> formats{};
    for(size_t i=0;i<stage.t.size() && i<128;++i) {
        auto &r=stage.t[i];
        if (!r.sampled2D) continue;
        u32 dynamicOffset=0;
        auto *entry=descriptor(state,r,dynamicOffset);
        if (!entry) continue;
        auto view=rt->desc.imageViews.find(entry->image.imageView);
        if (view==rt->desc.imageViews.end()) continue;
        auto im=rt->desc.images.find(view->second.image);
        if (im==rt->desc.images.end()) continue;
        input.imageHashes[i]=im->second.hash;
        const auto fmt=view->second.format?view->second.format:im->second.format;
        if (fmt && (im->second.width>4 || im->second.height>4)) layout.materialFormats[i]=fmt;
        formats[i]=layout.materialFormats[i]?layout.materialFormats[i]:fmt;
    }
    if (stage.outputs!=3 && stage.outputs!=31) return;
    const bool shadow=stage.outputs==31;
    int first=-1,linear=-1;
    auto &roles=input.materials;
    for(size_t j=0;j<stage.sampled.size() && j<8;++j) {
        auto i=stage.sampled[j];
        if (i>=formats.size() || stage.t[i].set!=1 || !formats[i]) continue;
        auto format=formats[i];
        if (format==83) {if (roles[2]<0) roles[2]=int(i);continue;}
        if (first<0) first=int(i);
        const bool srgb=format==99 || format==72 || format==75 || format==78 || format==29 || format==91;
        if (shadow) {
            if (srgb && roles[0]<0) roles[0]=int(i);
        } else if (roles[0]<0) roles[0]=int(i);
        else if (format==98) {
            if (roles[1]<0) roles[1]=int(i);
            else if (linear<0) linear=int(i);
        }
    }
    if (roles[0]<0) roles[0]=first;
    if (roles[2]<0) roles[2]=linear;
    if (roles[0]>=0) input.pixelFilter=rt->scripts.material_filter(shadow);
}
