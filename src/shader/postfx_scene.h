#pragma once
#include "efmi/rules.h"
#include <span>
#include <vector>

namespace ef {
// The game's final post-processing program, changed to write the scene colour
// it is about to grade: the linear value entering LogC, after exposure and
// post-exposure, with alpha 1. Early black outputs (split line, outside the
// viewport) stay. LUT sampling, sRGB encoding and dither become dead code.
struct PostfxScene {
    std::vector<u32> words;       // empty when the program is not recognised
    u32 lutSet{},lutBinding{};    // the grading LUT, read at the LogC coordinates
    const char *rejected{};       // why not, for scans
};
// Also accepts the output of postfx_edit, so a twin can follow the game's
// own twin when the radial blur is switched off.
PostfxScene postfx_scene(std::span<const u32> words);
}
