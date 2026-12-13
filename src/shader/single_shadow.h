#pragma once
#include "shader.h"
#include "efmi/shader_rule.h"

namespace ef {
struct ShadowSample {
    SingleShadow role{};
    int slot=-1;
};
ShadowSample single_shadow(std::span<const u32> code,const Interface &ps);
}
