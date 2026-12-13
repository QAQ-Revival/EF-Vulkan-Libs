#pragma once
#include "packet.h"

namespace ef::vk {
// Apply a state-only custom blend to the material and vertex layout already
// selected for this draw. The caller holds the ordinary command registry lock.
bool prepare_blend(VkCommandBuffer cmd,const CommandState &state,GraphicsPipeline &layout,
                   const Packet &packet,BatchDraw &draw);
void apply_normal(VkCommandBuffer cmd,const CommandState &state,GraphicsPipeline &layout,
                  const Packet &packet,BatchDraw &draw);
}
