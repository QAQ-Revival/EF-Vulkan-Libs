#pragma once
#include "shader.h"

namespace ef {
// Return the word holding the left input of the one proven fade comparison.
// Copy its right input over it to turn only that test into zero < zero.
// The module's IDs, instruction offsets and all other discards stay intact.
u32 camera_fade_operand(std::span<const u32> words);
}
