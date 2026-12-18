#pragma once
#include "script/scripts.h"
#include <vulkan/vulkan.h>

namespace ef::vk {
void begin_private(Input &input);
void apply_private(VkCommandBuffer cmd,Output &output);
}
