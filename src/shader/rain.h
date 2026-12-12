#pragma once
#include "shader.h"
#include <optional>

namespace ef {
// Returns an Interface::t index only when a whole descriptor can be replaced.
int rain_texture(std::span<const u32> words,const Interface &stage);

// Animated drops reuse the same image for an offset alpha lookup. Only the
// first OpLoad can be redirected. loadWord is relative to the original module.
struct RainSample {
    int texture;
    u32 variable;
    u32 loadWord;
};
std::optional<RainSample> rain_sample(std::span<const u32> words,const Interface &stage);
}
