#pragma once
#include "raster.h"
#include <array>
#include <cstdint>

namespace ef::vk {
void invalidateRestore(VkCommandBuffer cmd);

// Tiny creation-time proof. A copy pipeline need not have an indexed
// variant recipe. Its complete static state is restored by binding it.
struct RestorePipeline {
    std::uint64_t serial{};
    VkPrimitiveTopology topology=VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
    RasterRequirements raster{};
    bool stride{},blend{};
    std::uint32_t vertices{};
    static RestorePipeline inspect(const VkGraphicsPipelineCreateInfo &info,std::uint64_t serial);
};

// A zero epoch means no complete primary recording or an untracked mutation.
// Never retain a CommandState pointer across a recording reset.
struct RestoreTrace {
    std::uint64_t epoch{},revision{},pipeline{},layout{},index{};
    std::array<std::uint64_t,8> versions{};
    std::array<std::uint64_t,16> vertices{};
    std::uint32_t strides{};
    bool index2{};
    PFN_vkCmdSetViewport viewport{};
    PFN_vkCmdSetViewportWithCount viewportCount{};
    PFN_vkCmdSetScissor scissor{};
    PFN_vkCmdSetScissorWithCount scissorCount{};
    void reject() noexcept {epoch=0;}
    void bind(const RestorePipeline &p) noexcept {
        pipeline=p.serial;
        if (!p.stride) strides=0;
        ++revision;
    }
};
}
