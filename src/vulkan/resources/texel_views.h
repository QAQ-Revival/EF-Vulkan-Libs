#pragma once
#include "descriptors.h"

namespace ef::vk {
struct CommandState;
struct GraphicsPipeline;
const DescriptorState::TexelView *live_texel(const Descriptor &entry);
View texel_source(const CommandState &state,const Register &slot,const Descriptor &entry,int source);
VkBufferView bind_texel(VkCommandBuffer cmd,const CommandState &state,const GraphicsPipeline &layout,
                        DrawSlots::Stage stage,const Register &target,const View &view);
} // namespace ef::vk
