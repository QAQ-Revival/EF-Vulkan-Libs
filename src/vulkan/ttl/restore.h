#pragma once
#include "vulkan/draw/state.h"
#include "vulkan/recording.h"

namespace ef::ttl {
// Build this view from the live registries while holding the recording lock.
// No registry address, iterator or CommandState reference is retained.
struct LiveBindings {
    std::unordered_map<VkCommandBuffer,vk::Recording> &recordings;
    const std::unordered_map<VkCommandBuffer,vk::CommandState> &commands;
    const std::unordered_map<VkPipeline,vk::GraphicsPipeline> &pipelines;
    const vk::DescriptorState &descriptors;
    const std::unordered_map<VkBuffer,vk::Region> &buffers;
    VkDeviceSize uniformAlignment,storageAlignment;
};

class Restore {
    friend class PreparedBatch;
    vk::RestoreTrace trace;
    vk::RestorePipeline fixed;
    std::shared_ptr<const vk::PipelineLayout> layout;
    VkPipelineLayout base{};
    u32 count{};
    VkPipeline pipeline{};
    VkIndexType type{};
    vk::Bound ib{};
    VkDeviceSize indexSize{};
    std::array<vk::Bound,16> vb{};
    std::array<VkDeviceSize,16> sizes{},strides{};
    std::array<bool,16> sized{};
    std::array<vk::UseSet,8> sets;
    vk::RecordedRaster raster;
    std::optional<std::array<float,4>> blend;
    PFN_vkCmdBindIndexBuffer2 index2{};
    PFN_vkCmdBindVertexBuffers2 vertices2{};
    u32 touched{};
    bool geometry(const LiveBindings &,const vk::CommandState &) const noexcept;
    bool descriptors(const LiveBindings &,const vk::CommandState &) const noexcept;
    bool rasterState(const vk::CommandState &) const noexcept;
    bool capture(VkCommandBuffer cmd,const LiveBindings &live,VkDevice device,u32 overwritten);
    bool current(VkCommandBuffer cmd,const LiveBindings &live) const noexcept;
    void emit(VkCommandBuffer cmd,const vk::Loader &api) const noexcept;
};
}
