#pragma once
#include "state.h"

namespace ef::vk {
void plan_variants(const VkGraphicsPipelineCreateInfo &info,VkPipelineCache cache,
                   GraphicsPipeline &layout,const std::shared_ptr<RenderPass> &pass);
VkPipeline wide_pipeline(GraphicsPipeline &layout);
void reload_graphics(bool rulesChanged);
void pin_script(VkCommandBuffer cmd,GraphicsPipeline &layout,bool wide);
std::shared_ptr<CustomPipeline> custom_pipeline(GraphicsPipeline &layout,const std::shared_ptr<const GraphicsPass> &pass,
                                               bool wide,const RecordedRaster &raster);
VkPipeline effect_pipeline(GraphicsPipeline &layout,GraphicsPipeline::Variant &effect,bool wide,bool rain);
VkPipeline no_fade_pipeline(GraphicsPipeline &layout,const GraphicsPipeline::Variant *effect,bool wide,bool rain);
} // namespace ef::vk
