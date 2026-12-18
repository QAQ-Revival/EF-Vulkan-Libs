#pragma once
#include <filesystem>
#include <set>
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
    // LOD0 lock: routes lower-LOD draws to packs' LOD0 sections (lod_alias).
    // Packs listed off in ef-vulkan-lod0.ini keep ordinary LOD selection.
    bool lod0=true;
    std::set<std::string> lod0Off;
    bool lod0Valid=true;
    bool valid=true;
};
NativeOptions read_options(const std::filesystem::path &base,const NativeOptions &previous);
}
