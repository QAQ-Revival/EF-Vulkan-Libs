#pragma once
#include "state.h"

namespace ef::vk {
void plan_variants(const VkGraphicsPipelineCreateInfo &info,VkPipelineCache cache,
                   GraphicsPipeline &layout,const std::shared_ptr<RenderPass> &pass);
VkPipeline wide_pipeline(GraphicsPipeline &layout);
VkPipeline effect_pipeline(GraphicsPipeline &layout,GraphicsPipeline::Variant &effect,bool wide,bool rain);
} // namespace ef::vk
