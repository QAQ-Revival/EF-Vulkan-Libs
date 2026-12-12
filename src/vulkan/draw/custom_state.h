#pragma once
#include "script/scripts.h"
#include "shader/shader.h"

namespace ef::vk {
// Per-build copies. None of the overrides mutate the game snapshot.
struct CustomState {
    VkPipelineRasterizationStateCreateInfo raster{};
    VkPipelineDepthStencilStateCreateInfo depth{};
    VkPipelineColorBlendStateCreateInfo blend{};
    VkPipelineMultisampleStateCreateInfo samples{};
    std::vector<VkPipelineColorBlendAttachmentState> colors;

    bool apply(VkGraphicsPipelineCreateInfo &info,const GraphicsPass &pass,const Interface &ps,bool independentBlend);
};
} // namespace ef::vk
