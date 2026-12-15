#pragma once
#include "efmi/resources.h"
#include "shader/shader.h"
#include <cstring>

namespace ef {
// The script VM shares one parameter table across every program. Only
// compare a subset when all reads from this binding are statically known.
struct ParameterReads {
    size_t input=SIZE_MAX;
    std::vector<u32> offsets;
    bool equal(size_t index,const unsigned char *a,const unsigned char *b,size_t bytes) const {
        if (index!=input || bytes!=sizeof(Compute::params) || offsets.empty()) return !std::memcmp(a,b,bytes);
        for (auto offset:offsets)
            if (std::memcmp(a+offset,b+offset,4)) return false;
        return true;
    }
};
ParameterReads parameter_reads(std::span<const u32> words,const Interface &stage);
}
