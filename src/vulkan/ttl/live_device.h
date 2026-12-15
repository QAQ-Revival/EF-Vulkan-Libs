#pragma once
#include "pending.h"
#include "vulkan/frame/memory_budget.h"

namespace ef::ttl {
// Shared only among recordings of the current device. Entries created
// for an old pipeline cannot match a replacement with a recycled handle.
struct LiveDevice {
    LayerPool layers;
    std::uint64_t budgetSample{};
    VkCommandBuffer owner{};
    u32 frame{};
    std::map<std::pair<u32,u32>,MaskCode> masks;
    struct Cached {
        VkPipeline original{},selected{};
        std::shared_ptr<const ReplayPipeline> program;
    };
    std::vector<Cached> captures;
    Shaders composition;
    struct Surface;
    std::map<VkImageLayout,std::shared_ptr<Surface>> surfaces;

    LiveDevice(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceMemoryProperties &memory);
    bool begin(Pending &p,const vk::MemoryBudget &budget);
    std::shared_ptr<const ReplayPipeline> pipeline(const vk::GraphicsPipeline &,const vk::CommandState &,
        const vk::BatchDraw &,const Layer &);
    bool target(const Pending &,BatchTarget &);
};
} // namespace ef::ttl
