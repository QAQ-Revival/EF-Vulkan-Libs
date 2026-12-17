#pragma once
#include <vulkan/vulkan.h>
#include <filesystem>
#include <iosfwd>
#include <memory>
#include <span>

namespace ef::vk {
struct DescriptorState;
struct PipelineExport;
// Only the runtime-owned handle is persisted. The driver synchronizes
// cache access between pipeline creation threads.
struct GraphicsCache {
    VkPipelineCache handle{};
    PFN_vkDestroyPipelineCache destroy{};
    PFN_vkGetPipelineCacheData query{};
    VkPipelineCacheHeaderVersionOne expected{};
    std::filesystem::path file;
    uint32_t driver{},loadedBytes{},checksum{};
    bool used{};
    uint64_t nextExport{};
    std::shared_ptr<PipelineExport> pending;

    void start(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceProperties &properties,
               const std::filesystem::path &base,std::ostream &log);
    void close(VkDevice device,std::ostream &log);
    void checkpoint(VkDevice device,std::ostream &log,uint64_t nowMs);
    VkPipelineCache edited(VkPipelineCache supplied,std::span<const VkGraphicsPipelineCreateInfo> batch,
                           const DescriptorState &shaders) const;
    void recorded(VkPipelineCache cache) {if (cache && cache==handle) used=true;}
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
private:
    void collect(std::ostream &log);
};
}
