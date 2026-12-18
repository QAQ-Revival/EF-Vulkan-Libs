#pragma once
#include "scripts.h"

namespace ef::script {
// A Vulkan subpass keeps its attachment list. An explicitly unbound
// colour output therefore needs a zero write mask on that slot.
inline void disable_outputs(GraphicsPass &pass,u32 mask) {
    for (u32 i=0;i<8;++i)
        if (mask&(1u<<i)) pass.states.emplace_back("mask["+std::to_string(i)+"]","0");
    if (mask&(1u<<8)) {
        pass.states.emplace_back("depth_enable","false");
        pass.states.emplace_back("depth_write_mask","zero");
        pass.states.emplace_back("stencil_enable","false");
    }
}
} // namespace ef::script
