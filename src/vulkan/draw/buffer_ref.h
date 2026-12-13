#pragma once
#include "state.h"

namespace ef::vk {
VkDescriptorBufferInfo buffer_ref(const CommandState &state,const GraphicsPipeline &pipeline,
                                  DrawSlots::Stage stage,const Register &target,const View &view);
}
