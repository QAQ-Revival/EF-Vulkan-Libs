#pragma once
#include "resources.h"

namespace ef {
enum class CoreKernel : uint8_t {
    Unknown, InitializeBones, ImportRolling, ImportConstant, ConfigRolling, ConfigConstant,
    SetShape, LoadShape, DequantizeShape, CopyPosition
};
CoreKernel core_kernel(const std::filesystem::path &source);
// One previous allocation per active native skeleton. Other users of the
// importer keep the normal copy-on-write behaviour.
struct PaletteSpare {
    std::shared_ptr<Bytes> bytes;
    size_t prefix{};
};
void recycle_palette(Data &dst,PaletteSpare &spare);
// Bit zero is the current pose. Bit one is its motion history.
struct BoneImport {
    u32 requested=3,written{};
    PaletteSpare *spare{};
    // Only a native owner with a complete, matching pose can opt in.
    bool keepPrior{};
    u32 shortSource{};
};
// Static reason for a rejected bone import. Report it only if the fallback fails too.
bool core_dispatch(CoreKernel kernel,Compute &cs,InstanceWindow *window=nullptr,
                   std::string_view *reason=nullptr,BoneImport *selection=nullptr);
inline bool core_dispatch(const std::filesystem::path &source,Compute &cs,InstanceWindow *window=nullptr,
                          std::string_view *reason=nullptr) {
    return core_dispatch(core_kernel(source),cs,window,reason);
}
} // namespace ef
