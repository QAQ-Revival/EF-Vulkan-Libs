#pragma once
#include <filesystem>
#include <string>

namespace ef {
struct NativeOptions {
    std::string hudKey;
    bool glow=true,rain=true,translucency=true,menu=true,proportions=true;
    bool valid=true;
};
NativeOptions read_options(const std::filesystem::path &base,const NativeOptions &previous);
}
