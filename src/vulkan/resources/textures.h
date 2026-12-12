#pragma once
#include "images.h"

namespace ef::vk {
bool original_pixels(VkImageView handle,uint64_t serial,uint64_t revision,ef::ImagePixels *out);
} // namespace ef::vk
