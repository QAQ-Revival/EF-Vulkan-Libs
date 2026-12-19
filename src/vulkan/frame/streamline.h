#pragma once
#include <vulkan/vulkan.h>

namespace ef::vk {
// Observe the game's calls into NVIDIA Streamline (sl.interposer.dll), which
// sits above this runtime. Logging only: arguments and results pass through
// unchanged unless HDR output is engaged (hdr_output.h, which also declares
// the swapchain hook installer). Installed once, when a capture asks for it.
bool watch_streamline() noexcept;
}
