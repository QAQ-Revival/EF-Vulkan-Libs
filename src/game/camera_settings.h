#pragma once
#include "camera_math.h"
#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace ef::camera {
struct Settings {
    // The file exists. Without it the module stays disconnected.
    bool present{};
    bool enabled=true;
    // Virtual-key code per Action, 0 when unbound.
    std::array<int,ActionCount> keys{};
    // The toggle as written, for the single-key conflict check with scripts.
    std::string toggle;
    Speeds speeds;
    bool valid=true;
    Settings();
};
Settings parse_settings(std::string_view text);
// ef-vulkan-camera.ini beside the runtime. A malformed file keeps previous
// and marks it invalid.
Settings read_settings(const std::filesystem::path &base,const Settings &previous) noexcept;
}
