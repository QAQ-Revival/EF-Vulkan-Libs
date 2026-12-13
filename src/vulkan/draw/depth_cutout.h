#pragma once
namespace ef::vk {
struct GraphicsPipeline;
void remember_uv_source(const GraphicsPipeline &layout);
void forget_uv_source(const GraphicsPipeline &layout);
void prepare_depth_cutout(GraphicsPipeline &layout);
}
