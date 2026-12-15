#pragma once
namespace ef {struct Input;struct Packet;}
namespace ef::vk {
struct GraphicsPipeline;
struct BatchDraw;
void remember_uv_source(const GraphicsPipeline &layout);
void forget_uv_source(const GraphicsPipeline &layout);
void prepare_depth_cutout(GraphicsPipeline &layout,bool forward=false);
void note_mask_uv(GraphicsPipeline &layout,const Input &input,const Packet &packet,const BatchDraw &draw);
bool has_mask_uv(const GraphicsPipeline &layout,const Input &input,const Packet &packet,const BatchDraw &draw);
}
