VkResult VKAPI_CALL onCreateImage(VkDevice d,const VkImageCreateInfo *info,const VkAllocationCallbacks *a,VkImage *image) {
    auto r=api.CreateImage(d,info,a,image);
    if (r==VK_SUCCESS && d==active.load() && info->imageType==VK_IMAGE_TYPE_2D &&
        (info->usage&(VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))) {
        std::unique_lock lock(rt->guard);
        auto &entry=rt->desc.images[*image];
        entry={info->extent.width,info->extent.height,info->mipLevels,ef::dxgi_format(info->format),0,++rt->nextResource};
        entry.sampledUpload=info->arrayLayers==1 && info->samples==VK_SAMPLE_COUNT_1_BIT &&
            (info->usage&VK_IMAGE_USAGE_SAMPLED_BIT) && !(info->usage&(VK_IMAGE_USAGE_STORAGE_BIT |
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT));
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
            ++rt->nextResource,range.baseArrayLayer,range.layerCount,range.levelCount,info->components};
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
// Most uploads need only a location and checksum. Retain a bounded window
// of data for extents that active compute scripts capture from the game.
static constexpr size_t retentionBudget=128ull<<20;
static void retain_upload(DescriptorState::ImageInfo::Level &level,std::shared_ptr<const ef::Bytes> bytes) {
    auto &cache=rt->desc;
    while (!cache.retained.empty() && cache.retainedBytes+bytes->size()>retentionBudget) {
        cache.retainedBytes-=cache.retained.front()->size();
        cache.retained.pop_front();
    }
    level.retained=bytes;
    cache.retainedBytes+=bytes->size();
    cache.retained.push_back(std::move(bytes));
    ++cache.retainedUploads;
}
static bool original_pixels(VkImageView handle,uint64_t serial,uint64_t revision,ef::ImagePixels *out) {
    auto vi=rt->desc.imageViews.find(handle);
    if (vi==rt->desc.imageViews.end() || vi->second.serial!=serial) return false;
    const auto &view=vi->second;
    auto meta=rt->desc.images.find(view.image);
    if (meta==rt->desc.images.end()) return false;
    const auto &im=meta->second;
    if (im.revision!=revision || !im.sampledUpload || im.uploads.empty() || view.level>=im.mips) return false;
    const auto levels=std::min(view.levels,im.mips-view.level);
    for (u32 j=0;j<levels;++j) {
        const auto &level=im.uploads[view.level+j];
        if (!level.retained.expired()) continue;
        auto src=rt->buffers.find(level.buffer);
        if (src==rt->buffers.end() || src->second.serial!=level.serial) return false;
    }
    if (!out) return true;
    out->format=ef::image_format(view.format?view.format:im.format);
    out->components=view.components;
    out->width=std::max(1u,im.width>>view.level);out->height=std::max(1u,im.height>>view.level);
    if (!ef::plan_levels(*out,levels)) return false;
    for (u32 j=0;j<levels;++j) {
        auto &level=meta->second.uploads[view.level+j];
        const auto &dst=out->levels[j];
        const auto size=ef::image_bytes(out->format,dst.imageExtent.width,dst.imageExtent.height);
        auto target=out->bytes.data()+dst.bufferOffset;
        if (auto saved=level.retained.lock()) {
            if (saved->size()!=size) return false;
            std::memcpy(target,saved->data(),size);
            ++rt->desc.retainedHits;
            continue;
        }
        auto data=mapped_bytes({level.buffer,level.offset},size);
        if (data.size()!=size) return false;
        ef::copy_mapped(target,data.data(),size);
        if (ef::crc32c(target,size)!=level.crc) {
            // A recycled staging range is no longer a trustworthy source.
            // Do not keep rereading it on every draw until the next upload.
            level={};
            ++rt->desc.staleUploads;
            return false;
        }
    }
    ++rt->gameImagesRead;
    return true;
}
static void track_texture_upload(VkBuffer buffer,VkImage image,u32 count,const auto *copies) {
    if (!active.load()) return;
    std::unique_lock lock(rt->guard);
    auto found=rt->desc.images.find(image);
    if (found==rt->desc.images.end() || !found->second.format) return;
    auto &im=found->second;
    auto source=rt->buffers.find(buffer);
    ++im.revision;
    const bool keep=im.sampledUpload && rt->scripts.reads_game_texture(im.width,im.height);
    for(u32 i=0;i<count;++i) {
        const auto &c=copies[i];
        const auto level=c.imageSubresource.mipLevel;
        if (level>=im.mips) continue;
        if (!level) im.hash=0;
        if (!im.uploads.empty()) im.uploads[level]={};
        if (level && !im.sampledUpload) continue;
        const auto width=std::max(1u,im.width>>level),height=std::max(1u,im.height>>level);
        if (c.imageOffset.x || c.imageOffset.y || c.imageOffset.z ||
            (c.bufferRowLength && c.bufferRowLength!=width) ||
            c.imageExtent.width!=width || c.imageExtent.height!=height) continue;
        const auto size=ef::image_bytes(ef::image_format(im.format),width,height);
        if (!size || source==rt->buffers.end()) continue;
        auto data=mapped_bytes({buffer,c.bufferOffset},size);
        if (data.size()!=size) continue;
        // EFMI's matching hash uses the top-level prefix and description.
        // Preserve that hash separately from the full upload checksum.
        Timing::Measure timer{rt->textureHashCost};
        const auto prefix=level?size:std::min<size_t>(size_t(width)*height,size);
        rt->textureHashBytes+=im.sampledUpload?size:prefix;
        std::shared_ptr<ef::Bytes> saved;
        if (keep && size<=retentionBudget) {
            saved=std::make_shared<ef::Bytes>(size);
            ef::copy_mapped(saved->data(),data.data(),size);
        }
        auto crc=saved?ef::crc32c(saved->data(),prefix):ef::mapped_crc(data.data(),prefix);
        if (!level) {
            const u32 desc[]{width,height,im.mips,1,im.format,1,0,0,8,0,0};
            im.hash=ef::crc32c(desc,sizeof(desc),crc);
        }
        if (!im.sampledUpload) continue;
        if (size>prefix) crc=saved?ef::crc32c(saved->data()+prefix,size-prefix,crc):
            ef::mapped_crc(data.data()+prefix,size-prefix,crc);
        if (im.uploads.empty()) im.uploads.resize(im.mips);
        auto &upload=im.uploads[level];
        upload={buffer,source->second.serial,c.bufferOffset,crc};
        if (saved) retain_upload(upload,std::move(saved));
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

// GPU writes supersede a preceding host upload. The staging allocation
// may still exist with its old contents, so checking it alone is insufficient.
static void discard_image_upload(VkImage image,u32 count,const auto *regions) {
    if (!active.load()) return;
    std::unique_lock lock(rt->guard);
    auto it=rt->desc.images.find(image);
    if (it==rt->desc.images.end() || !it->second.sampledUpload) return;
    auto &im=it->second;
    ++im.revision;
    for (u32 i=0;i<count;++i) {
        const auto &region=regions[i];
        u32 first,levels=1;
        if constexpr (requires {region.dstSubresource;}) first=region.dstSubresource.mipLevel;
        else {first=region.baseMipLevel;levels=region.levelCount;}
        if (!first) im.hash=0;
        if (first>=im.uploads.size()) continue;
        levels=std::min(levels,u32(im.uploads.size())-first);
        for (u32 j=0;j<levels;++j) im.uploads[first+j]={};
    }
}
void onCmdClearColorImage(PFN_vkCmdClearColorImage next,VkCommandBuffer cmd,VkImage image,VkImageLayout layout,
    const VkClearColorValue *value,u32 count,const VkImageSubresourceRange *ranges) {
    discard_image_upload(image,count,ranges);
    next(cmd,image,layout,value,count,ranges);
}
void onCmdCopyImage(PFN_vkCmdCopyImage next,VkCommandBuffer cmd,VkImage src,VkImageLayout from,
    VkImage dst,VkImageLayout to,u32 count,const VkImageCopy *copies) {
    discard_image_upload(dst,count,copies);
    next(cmd,src,from,dst,to,count,copies);
}
void onCmdBlitImage(PFN_vkCmdBlitImage next,VkCommandBuffer cmd,VkImage src,VkImageLayout from,
    VkImage dst,VkImageLayout to,u32 count,const VkImageBlit *copies,VkFilter filter) {
    discard_image_upload(dst,count,copies);
    next(cmd,src,from,dst,to,count,copies,filter);
}
void onCmdResolveImage(PFN_vkCmdResolveImage next,VkCommandBuffer cmd,VkImage src,VkImageLayout from,
    VkImage dst,VkImageLayout to,u32 count,const VkImageResolve *copies) {
    discard_image_upload(dst,count,copies);
    next(cmd,src,from,dst,to,count,copies);
}
void onCmdCopyImage2(PFN_vkCmdCopyImage2 next,VkCommandBuffer cmd,const VkCopyImageInfo2 *i) {
    discard_image_upload(i->dstImage,i->regionCount,i->pRegions);
    next(cmd,i);
}
void onCmdBlitImage2(PFN_vkCmdBlitImage2 next,VkCommandBuffer cmd,const VkBlitImageInfo2 *i) {
    discard_image_upload(i->dstImage,i->regionCount,i->pRegions);
    next(cmd,i);
}
void onCmdResolveImage2(PFN_vkCmdResolveImage2 next,VkCommandBuffer cmd,const VkResolveImageInfo2 *i) {
    discard_image_upload(i->dstImage,i->regionCount,i->pRegions);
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
