#pragma once
#include "shader.h"

namespace ef {
// Return the word holding the left input of the one proven fade comparison.
// Copy its right input over it to turn only that test into zero < zero.
// The module's IDs, instruction offsets and all other discards stay intact.
u32 camera_fade_operand(std::span<const u32> words);

// Module-wide screen-door suppression, including passes with no Mod draw.
// Empty means leave the supplied module unchanged.
struct VisibleShader {
    enum Kind : u32 { Distance=1,Opacity=2,Coverage=4 };
    u32 modes{};
    std::vector<u32> words;
};
VisibleShader visible_shader(std::span<const u32> words);
}
