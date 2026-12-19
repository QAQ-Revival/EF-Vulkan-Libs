#pragma once
#include <string_view>

namespace ef {
// Virtual-key code of a script key name, with an optional vk_ prefix.
// 0 if the name is unknown. Shared by script keys and ef-vulkan-camera.ini.
int virtual_key(std::string_view name);
}
