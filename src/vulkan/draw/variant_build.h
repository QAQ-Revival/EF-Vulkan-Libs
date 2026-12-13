#pragma once
#include "state.h"

namespace ef::vk {
struct PipelineOverrides {
    VkShaderModule vs{},ps{};
    u32 extra{};
    ~PipelineOverrides();
};
VkShaderModule variant_module(std::span<const u32> words);
VkPipeline build_variant(GraphicsPipeline &layout,const VkGraphicsPipelineCreateInfo &original,VkPipelineCache cache,
    bool wide,const GraphicsPipeline::Variant *effect,bool rain,bool noFade=false,const PipelineOverrides *custom=nullptr);
} // namespace ef::vk
