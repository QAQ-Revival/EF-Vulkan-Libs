#pragma once
#include "surface.h"
#include "script/scripts.h"
#include "shader/shader.h"

namespace ef::vk {
bool link_overlay(OverlayPipeline &pipeline,const Interface &stage,std::vector<u32> &words,bool builtin);
bool bind_overlay(VkCommandBuffer cmd,const Surface &surface,VkDescriptorSet set,
                  const OverlayPipeline &pipeline,const OverlayItem &item,const OverlayTargets *targets);
}
