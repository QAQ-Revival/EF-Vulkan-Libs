#pragma once
#include "shader.h"

namespace ef {
// Require direct texture sampling in a compatible colour pass using
// the exact same vertex program before extending a depth interface.
bool samples_uv0(std::span<const u32> words,const Interface &pixel);
std::vector<u32> depth_fragment_input(const Interface &vertex,std::span<const u32> target,u32 set);
} // namespace ef
