#pragma once
#include "shader.h"

namespace ef {
// FaceShadow's dedicated red-channel mask. A descriptor shared with another
// pipeline stage must still be ruled out before rebinding this Interface::t slot.
int discard_texture(std::span<const u32> words,const Interface &stage);
}
