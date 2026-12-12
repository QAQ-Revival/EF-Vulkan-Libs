#pragma once
#include <windows.h>
#include <filesystem>

namespace ef::vk {
bool start_runtime(HMODULE loader, const std::filesystem::path &base);
} // namespace ef::vk
