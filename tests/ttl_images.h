#pragma once
#include "ttl_pixels.h"
#include <cstring>

namespace ttl_test {
// Each array slice gets an independent 2D view, as required by the shader.
struct Image {
    VkDevice d{};
    VkImage image{};
    VkDeviceMemory memory{};
    std::vector<VkImageView> views;
    VkImageSubresourceRange range{};
    VkBufferImageCopy region{};

    void create(const Device &dev,VkFormat format,U count,VkImageUsageFlags usage,
                VkImageAspectFlags aspect,VkDeviceSize offset,VkExtent2D area=extent) {
        d=dev.d;
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(dev.gpu,format,&props);
        const auto flags=props.optimalTilingFeatures;
        if (usage&VK_IMAGE_USAGE_SAMPLED_BIT) CHECK(flags&VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
        if (usage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) CHECK(flags&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT);
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType=VK_IMAGE_TYPE_2D;info.format=format;info.extent={area.width,area.height,1};
        info.mipLevels=1;info.arrayLayers=count;info.samples=VK_SAMPLE_COUNT_1_BIT;
        info.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|usage;
        VK(vkCreateImage(d,&info,nullptr,&image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(d,image,&req);
        memory=dev.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkBindImageMemory(d,image,memory,0));
        range={aspect,0,1,0,count};
        region.bufferOffset=offset;region.imageExtent=info.extent;
        region.imageSubresource={aspect,0,0,count};
        views.resize(count);
        for (U i=0;i<count;++i) {
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image=image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=format;
            view.subresourceRange={aspect,0,1,i,1};
            VK(vkCreateImageView(d,&view,nullptr,&views[i]));
        }
    }

    void barrier(VkCommandBuffer cmd,VkImageLayout before,VkImageLayout after,
                 VkPipelineStageFlags src,VkAccessFlags srcAccess,
                 VkPipelineStageFlags dst,VkAccessFlags dstAccess) const {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask=srcAccess;b.dstAccessMask=dstAccess;
        b.oldLayout=before;b.newLayout=after;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=image;b.subresourceRange=range;
        vkCmdPipelineBarrier(cmd,src,dst,0,0,nullptr,0,nullptr,1,&b);
    }

    void upload(VkCommandBuffer cmd,VkBuffer buffer,VkImageLayout target) const {
        constexpr auto copy=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier(cmd,VK_IMAGE_LAYOUT_UNDEFINED,copy,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(cmd,buffer,image,copy,1,&region);
        const bool color=target==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier(cmd,copy,target,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
            color?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            color?VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:VK_ACCESS_SHADER_READ_BIT);
    }

    ~Image() {
        for (auto view:views) if (view) vkDestroyImageView(d,view,nullptr);
        if (image) vkDestroyImage(d,image,nullptr);
        if (memory) vkFreeMemory(d,memory,nullptr);
    }
};

struct Images {
    VkDevice d{};
    VkBuffer staging{};
    VkDeviceMemory memory{};
    void *mapped{};
    Image colors,depths,output;
    static constexpr auto depthLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    static constexpr auto outputFormat=VK_FORMAT_R32G32B32A32_SFLOAT;
    using Result=std::array<Frame,pairs>;

    void create(const Device &dev,const Upload &data) {
        d=dev.d;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size=sizeof(Upload)+sizeof(Result);
        info.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateBuffer(d,&info,nullptr,&staging));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(d,staging,&req);
        memory=dev.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK(vkBindBufferMemory(d,staging,memory,0));
        VK(vkMapMemory(d,memory,0,info.size,0,&mapped));
        std::memcpy(mapped,&data,sizeof(data));
        colors.create(dev,VK_FORMAT_R16G16B16A16_SFLOAT,faces,VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT,offsetof(Upload,rgba));
        depths.create(dev,VK_FORMAT_D32_SFLOAT,faces+1,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            VK_IMAGE_ASPECT_DEPTH_BIT,offsetof(Upload,z));
        output.create(dev,outputFormat,pairs,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT,offsetof(Upload,background));
    }
    void upload(VkCommandBuffer cmd) const {
        colors.upload(cmd,staging,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        depths.upload(cmd,staging,depthLayout);
        output.upload(cmd,staging,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    void download(VkCommandBuffer cmd) const {
        output.barrier(cmd,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        auto region=output.region;
        region.bufferOffset=sizeof(Upload);
        vkCmdCopyImageToBuffer(cmd,output.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,staging,1,&region);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
    }
    Result read() const {
        Result result{};
        std::memcpy(&result,static_cast<const unsigned char *>(mapped)+sizeof(Upload),sizeof(result));
        return result;
    }
    ~Images() {
        if (mapped) vkUnmapMemory(d,memory);
        if (staging) vkDestroyBuffer(d,staging,nullptr);
        if (memory) vkFreeMemory(d,memory,nullptr);
    }
};
}
