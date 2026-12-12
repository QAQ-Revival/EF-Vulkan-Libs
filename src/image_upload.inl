    // Relative includes are resolved under the shader directory. No compiler
    // process, system include directories or absolute filenames are used.
    static bool include_file(const std::filesystem::path &path,std::string &out,unsigned nesting) {
        if (nesting>12) return false;
        std::ifstream input(path);
        if (!input) return false;
        for (std::string line;std::getline(input,line);) {
            if (line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
            auto at=line.find_first_not_of(" \t");
            if (at!=line.npos && line.compare(at,8,"#include")==0) {
                auto a=line.find('"',at+8);
                auto b=line.rfind('"');
                if (a==line.npos || b<=a) return false;
                auto relative=std::filesystem::u8path(line.substr(a+1,b-a-1));
                if (relative.has_root_path() || relative.native().find(L':')!=std::wstring::npos) return false;
                for (const auto &part:relative) if (part=="..") return false;
                if (!include_file(path.parent_path()/relative,out,nesting+1)) return false;
            } else out+=line+'\n';
            if (out.size()>8*1024*1024) return false;
        }
        return true;
    }

    bool begin() {
        if (lost || !queue || ResetCommandPool(d,pool,0)!=VK_SUCCESS) return false;
        VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        info.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        return BeginCommandBuffer(cmd,&info)==VK_SUCCESS;
    }
    bool finish(uint64_t &waitNs) {
        if (EndCommandBuffer(cmd)!=VK_SUCCESS || ResetFences(d,1,&fence)!=VK_SUCCESS) return false;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        const auto start=Clock::now();
        if (QueueSubmit(queue,1,&submit,fence)!=VK_SUCCESS) {lost=true;return false;}
        stats.submitNs+=elapsed(start);
        const auto waiting=Clock::now();
        const auto result=WaitForFences(d,1,&fence,VK_TRUE,UINT64_MAX);
        waitNs+=elapsed(waiting);
        if (result!=VK_SUCCESS) lost=true;
        return !lost;
    }

    static bool texture_type(VkDescriptorType type) {
        return type==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE || type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
               type==VK_DESCRIPTOR_TYPE_SAMPLER;
    }
    std::shared_ptr<Texture> ensure_image(std::shared_ptr<Data> data,bool write) {
        if (!data || (!data->image && data->file.empty()) || !queue || lost) return {};
        // Never substitute a cleared Mod texture for a bound game image.
        // Compute queues may not own the original image or its layout.
        if (data->gamePixels && (write || !data->gamePixels(nullptr))) return {};
        if (write) data->before_write();
        if (data->texture && (!write || (data->texture.use_count()==1 &&
            data->texture->format==VK_FORMAT_R8G8B8A8_UNORM))) return data->texture;
        auto old=data->texture;
        ImagePixels pixels;
        const bool fromFile=!old && !data->file.empty();
        const bool fromGame=!old && bool(data->gamePixels);
        if (fromGame && !data->gamePixels(&pixels)) return {};
        if (fromFile) {
            const auto decoding=Clock::now();
            const auto loaded=read_pixels(data->file,pixels);
            stats.decodeNs+=elapsed(decoding);
            if (!loaded) return {};
            ++stats.decoded;
            data->image=true;
            data->width=pixels.width;data->height=pixels.height;
            data->mips=u32(pixels.levels.size());
            data->fileInspected=true;
            if (data->format.empty()) data->format="dxgi"+std::to_string(dxgi_format(pixels.format));
            if (pixels.format==VK_FORMAT_R8G8B8A8_UNORM || pixels.format==VK_FORMAT_R8G8B8A8_SRGB) {
                if (data->format=="r8g8b8a8_unorm_srgb") pixels.format=VK_FORMAT_R8G8B8A8_SRGB;
                if (data->format=="r8g8b8a8_unorm") pixels.format=VK_FORMAT_R8G8B8A8_UNORM;
            }
        }
        if (!data->width || !data->height || data->width>16384 || data->height>16384) return {};
        auto t=std::make_shared<Texture>();
        t->createView=CreateImageView;
        t->device=d;t->destroy=DestroyImage;t->destroyView=DestroyImageView;t->freeMemory=FreeMemory;
        t->width=data->width;t->height=data->height;
        const auto maxLevels=u32(std::bit_width(std::max(t->width,t->height)));
        t->mips=old?old->mips:data->mips?std::min(data->mips,maxLevels):maxLevels;
        t->format=old?old->format:(fromFile || fromGame)?pixels.format:data->format=="r32_uint"?VK_FORMAT_R32_UINT:VK_FORMAT_R8G8B8A8_UNORM;
        t->components=old?old->components:pixels.components;
        if (write && t->format==VK_FORMAT_R8G8B8A8_SRGB) t->format=VK_FORMAT_R8G8B8A8_UNORM;
        const bool writable=!fromGame && t->format==VK_FORMAT_R8G8B8A8_UNORM;
        if (write && !writable) return {};
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        if (paired_format(t->format)!=VK_FORMAT_UNDEFINED) ci.flags|=VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        ci.imageType=VK_IMAGE_TYPE_2D;ci.extent={t->width,t->height,1};
        ci.format=t->format;ci.arrayLayers=1;ci.mipLevels=t->mips;ci.samples=VK_SAMPLE_COUNT_1_BIT;
        ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (writable) ci.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
        if (families.size()>1) {
            ci.sharingMode=VK_SHARING_MODE_CONCURRENT;
            ci.queueFamilyIndexCount=u32(families.size());
            ci.pQueueFamilyIndices=families.data();
        }
        if (CreateImage(d,&ci,nullptr,&t->image)!=VK_SUCCESS) return {};
        VkMemoryRequirements requirements{};
        GetImageMemoryRequirements(d,t->image,&requirements);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=requirements.size;
        for(u32 i=0;i<properties.memoryTypeCount;++i) if ((requirements.memoryTypeBits&(1u<<i)) &&
            (properties.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            ai.memoryTypeIndex=i;
            if (AllocateMemory(d,&ai,nullptr,&t->memory)==VK_SUCCESS) break;
        }
        if (!t->memory || BindImageMemory(d,t->image,t->memory,0)!=VK_SUCCESS) return {};
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=t->image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=t->format;vi.components=t->components;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,t->mips,0,1};
        if (CreateImageView(d,&vi,nullptr,&t->view)!=VK_SUCCESS) return {};
        if (fromFile || fromGame) {
            if (!allocate(pixels.bytes.size())) return {};
            memcpy(mapped,pixels.bytes.data(),pixels.bytes.size());
        }
        if (!begin()) return {};
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.image=t->image;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange=vi.subresourceRange;
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        if (fromFile || fromGame) {
            CmdCopyBufferToImage(cmd,scratch,t->image,barrier.newLayout,t->mips,pixels.levels.data());
        } else if (old) {
            std::vector<VkImageCopy> copies(t->mips);
            for (u32 i=0;i<t->mips;++i) {
                auto &copy=copies[i];
                copy.srcSubresource=copy.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,i,0,1};
                copy.extent={std::max(1u,t->width>>i),std::max(1u,t->height>>i),1};
            }
            CmdCopyImage(cmd,old->image,VK_IMAGE_LAYOUT_GENERAL,t->image,barrier.newLayout,t->mips,copies.data());
        } else {
            VkClearColorValue zero{};
            if (data->opaqueBlank) zero.float32[3]=1;
            CmdClearColorImage(cmd,t->image,barrier.newLayout,&zero,1,&vi.subresourceRange);
        }
        barrier.oldLayout=barrier.newLayout;
        barrier.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        if (!finish(stats.imageWaitNs)) return {};
        ++stats.images;
        data->texture=t;
        return t;
    }
    bool image_binding(const Register &r,Compute &cs,VkDescriptorImageInfo &image) {
        if (r.type==VK_DESCRIPTOR_TYPE_SAMPLER) {
            if (!sampler) {
                VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                si.magFilter=si.minFilter=VK_FILTER_LINEAR;
                si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;si.maxLod=VK_LOD_CLAMP_NONE;
                si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                if (CreateSampler(d,&si,nullptr,&sampler)!=VK_SUCCESS) return false;
            }
            image.sampler=sampler;
            return true;
        }
        bool write=r.type==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        if (write?(r.binding<192 || r.binding>=208):(r.binding<32 || r.binding>=160)) return false;
        auto &v=write?cs.uav[r.binding-192]:cs.inputs[r.binding-32];
        auto &dummy=write?discard:r.uintImage?blankUint:blank;
        if (!v.data && !dummy.data) {
            dummy.data=std::make_shared<Data>();dummy.data->image=true;
            if (r.uintImage) dummy.data->format="r32_uint";
            dummy.data->width=dummy.data->height=1;
        }
        auto t=ensure_image(v.data?v.data:dummy.data,write);
        if (!t) return false;
        if (r.uintImage!=(t->format==VK_FORMAT_R32_UINT || t->format==VK_FORMAT_R16_UINT ||
            t->format==VK_FORMAT_R8_UINT)) return false;
        image.imageView=write?t->storage():t->sampled(v.viewFormat);
        image.imageLayout=VK_IMAGE_LAYOUT_GENERAL;
        return image.imageView!=VK_NULL_HANDLE;
    }
