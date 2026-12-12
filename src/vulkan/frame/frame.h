#pragma once
#include <cstdint>

namespace ef::vk {
void sample_menu_key(uint64_t now);
void end_frame(char boundary);
void log_frame();
} // namespace ef::vk
