#pragma once
#include "skeleton.h"
#include "efmi/weighted_bones.h"
#include <map>

namespace ef::rig {
// The same destination can move to another component between LODs.
// Keep winners per bone, separately for the current and history lanes.
class WeightedPalette {
    struct Slot {
        uint64_t frame{};
        float scale=1;
        std::vector<u32> winners;
        std::map<u32,Selection> latest;
    };
    std::vector<Slot> slots;
    std::map<std::pair<u32,u32>,BoneWeights> tables;
public:
    bool prepare(const Layout &layout);
    void clear(u32 slot) {slots[slot]={};}
    Selection selected(uint64_t frame,u32 slot,u32 component) const;
    Selection update(const Layout &layout,const Input &in,Compute &cs,PaletteSpare &spare);
};
}
