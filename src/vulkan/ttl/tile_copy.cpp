#include "capture_internal.h"

namespace ef::ttl {
// Called exactly before a CLEAR in the live workspace. Copy both faces of
// the completed pair without rerasterizing or changing the viewport origin.
void Layer::archive(VkCommandBuffer cmd,const Layer &destination,VkRect2D area) const {
    const auto &api=*state->api;
    const auto &dst=*destination.state;
    constexpr auto sourceLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    constexpr auto targetLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    const VkImage sources[]={state->color.image,state->depth.image};
    const VkImage targets[]={dst.color.image,dst.depth.image};
    const VkImageLayout readable[]={VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkImageAspectFlags aspects[]={VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_ASPECT_DEPTH_BIT};
    VkImageMemoryBarrier before[4]{},after[2]{};
    for (unsigned i=0;i<2;++i) {
        auto &src=before[i];
        src.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        src.srcAccessMask=VK_ACCESS_SHADER_READ_BIT|
            (i?VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT:VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        src.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        src.oldLayout=readable[i];src.newLayout=sourceLayout;
        src.srcQueueFamilyIndex=src.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        src.image=sources[i];src.subresourceRange={aspects[i],0,1,0,2};
        auto &out=before[2+i];
        out=src;out.image=targets[i];
        out.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;out.newLayout=targetLayout;
        out.srcAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
        out.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        after[i]=out;
        after[i].oldLayout=targetLayout;after[i].newLayout=readable[i];
        after[i].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;after[i].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    }
    constexpr auto previous=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT;
    api.CmdPipelineBarrier(cmd,previous,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,4,before);
    for (unsigned i=0;i<2;++i) {
        VkImageCopy copy{};
        copy.srcSubresource=copy.dstSubresource={aspects[i],0,0,2};
        copy.srcOffset={area.offset.x,area.offset.y,0};
        copy.extent={area.extent.width,area.extent.height,1};
        api.CmdCopyImage(cmd,sources[i],sourceLayout,targets[i],targetLayout,1,&copy);
    }
    // The following clear pass starts from UNDEFINED. Its external dependency
    // waits for transfer reads before overwriting the live source attachments.
    api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           0,0,nullptr,0,nullptr,2,after);
}
}
