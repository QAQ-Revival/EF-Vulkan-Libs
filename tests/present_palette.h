#pragma once
#include <filesystem>
#include <fstream>

namespace overlay_fixture {
inline void palette(const std::filesystem::path &mods) {
    std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,menu-palette\nentry=menu.ini\n";
    std::ofstream(mods/"menu.efvk")<<R"ini(namespace=Swatch
[Constants]
global $x=0
global $y=0.088
global $w=1
global $h=1
global $aspect=1
global $hval=0.5
global $sval=1
global $has_s=1
[Present]
palette.draw=Swatch
)ini";
}
}
