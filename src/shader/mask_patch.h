#pragma once
#include "shader.h"
#include "efmi/shader_rule.h"

namespace ef {
bool mask_matches(std::span<const u32> code,const Interface &pixel,const ShaderRule &rule);
bool insert_mask(std::string &text,const MaskRule &mask,size_t group);
}
