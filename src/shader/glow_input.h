#pragma once
#include "shader.h"

namespace ef {
// Only for two-colour fragments without a location-zero input.
struct GlowInput {
    u32 varying{},sampled{};
    bool noSurface{};
};
GlowInput glow_input(std::span<const u32> words,const Interface &ps);
}
