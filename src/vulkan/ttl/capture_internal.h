#pragma once
#include "capture.h"
#include <array>

namespace ef::ttl {
struct CaptureDevice {
    VkDevice d{};
#define CAPTURE_CALLS(X) X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) \
    X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) \
    X(BindImageMemory) X(CreateImageView) X(DestroyImageView) X(CreateShaderModule) X(DestroyShaderModule) \
    X(CreateGraphicsPipelines) X(DestroyPipeline) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
    X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdSetViewport) X(CmdSetScissor) X(CmdBindPipeline) \
    X(CmdBindDescriptorSets) X(CmdDrawIndexed) X(CmdPipelineBarrier) X(CmdCopyImage)
#define DECLARE(name) PFN_vk##name name{};
    CAPTURE_CALLS(DECLARE)
#undef DECLARE
    bool load(VkDevice device,PFN_vkGetDeviceProcAddr get) {
        d=device;
#define LOOKUP(name) name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name)); if (!name) return false;
        CAPTURE_CALLS(LOOKUP)
#undef LOOKUP
        return true;
    }
#undef CAPTURE_CALLS
};

struct Layer::State {
    struct Image {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view[2]{};
    } color,depth;
    std::shared_ptr<CaptureDevice> api;
    VkExtent2D extent{};
    VkRenderPass pass{},keep{};
    VkDeviceSize bytes{},limit{};
    VkImageUsageFlags transfer{};
    VkFramebuffer targets[2]{};
    ~State();
    VkResult renderPass(bool preserve);
    VkResult allocate(Image &image,const VkPhysicalDeviceMemoryProperties &memory,bool z);
};
}
