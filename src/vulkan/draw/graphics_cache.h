#pragma once
#include <vulkan/vulkan.h>
#include <span>

namespace ef::vk {
// Device lifetime only. The driver synchronizes cache access between
// pipeline creation threads. No caller-owned handle survives the call.
struct GraphicsCache {
    VkPipelineCache handle{};
    PFN_vkDestroyPipelineCache destroy{};

    void start(VkDevice device,PFN_vkGetDeviceProcAddr get) {
        if (!get) return;
        auto create=reinterpret_cast<PFN_vkCreatePipelineCache>(get(device,"vkCreatePipelineCache"));
        destroy=reinterpret_cast<PFN_vkDestroyPipelineCache>(get(device,"vkDestroyPipelineCache"));
        VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        if (create && destroy && create(device,&info,nullptr,&handle)!=VK_SUCCESS) handle=nullptr;
    }
    void close(VkDevice device) {
        if (handle) destroy(device,handle,nullptr);
        handle=nullptr;
    }
    VkPipelineCache select(VkPipelineCache supplied,std::span<const VkGraphicsPipelineCreateInfo> batch) const {
        if (supplied || !handle) return supplied;
        // Binary imports and capture requests require a null cache. Preserve
        // feedback semantics and leave unknown or flagged batches untouched.
        for (const auto &info:batch) {
            if (info.flags) return nullptr;
            for (auto p=static_cast<const VkBaseInStructure *>(info.pNext);p;p=p->pNext)
                if (p->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) return nullptr;
        }
        return handle;
    }
};
}
