#pragma once
#include <array>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace ef::vk {
// Static state only. A direct RGB write does not establish pixel coverage
// or the absence of a later copy, resolve or compute pass.
struct ColourOutput {
    enum class Mode : std::uint8_t { Unknown, Direct, Blend, Partial, Disabled, Logic };
    std::array<Mode,8> slots{};
    // Factors and write mask of each inspected slot, for capture rows.
    std::array<VkPipelineColorBlendAttachmentState,8> blends{};
    static ColourOutput inspect(const VkGraphicsPipelineCreateInfo &info,std::uint32_t bound);
    const char *name(std::uint32_t index) const noexcept;
};
} // namespace ef::vk
