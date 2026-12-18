#pragma once
#include <filesystem>
#include <string>

namespace ef {
struct NativeOptions {
    std::string hudKey;
    bool glow=true,rain=true,translucency=true,menu=true,proportions=true;
    // Default for a native material that sets no per-draw fade rule itself.
    bool noFade=true;
    // Off binds a twin of the game's final post-processing pass without
    // the radial blur of skills and dashes.
    bool radialBlur=true;
    bool valid=true;
};
NativeOptions read_options(const std::filesystem::path &base,const NativeOptions &previous);
}
