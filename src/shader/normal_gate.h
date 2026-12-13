#pragma once
#include "shader.h"

namespace ef {
std::vector<u32> smooth_normal(std::span<const u32> words,const Interface &vertex);
}
