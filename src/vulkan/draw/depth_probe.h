#pragma once
#include "efmi/rules.h"
#include <array>

namespace ef {
// A pipeline may make just one depth field dynamic. Commands observed
// before another sample are not evidence of a value in this sample.
struct SampledDepth {
    enum Field : u32 { Test,Write,Compare,Stencil };
    u32 sample{};
    std::array<int,4> values{-1,-1,-1,-1};
    void update(u32 start,Field field,int value) {
        if (start!=sample) {values.fill(-1);sample=start;}
        values[field]=value;
    }
    int get(u32 start,u32 dynamic,Field field,int fixed) const {
        if (!(dynamic & (1u<<field))) return fixed;
        return sample==start?values[field]:-1;
    }
};

}
