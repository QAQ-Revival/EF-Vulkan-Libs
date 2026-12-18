#pragma once
#include "efmi/rules.h"
#include <span>
#include <vector>

namespace ef {
// Effects that the game composes inside its post-processing programs. An
// edit keeps every input, output and binding, and removes only the effect.
enum class Postfx : unsigned char {None,RadialBlur};
struct PostfxEdit {
    Postfx effect{};
    std::vector<u32> words;
};
PostfxEdit postfx_edit(std::span<const u32> words);
const char *postfx_name(Postfx effect);
}
