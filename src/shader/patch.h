#pragma once
#include "shader.h"
#include "efmi/shader_rule.h"
namespace ef {
struct RainSample;
struct Patched {
    std::vector<u32> words;
    u32 matched{};
    bool glow{},mask{};
};
Patched patch_fragment(std::span<const u32> words, const Interface &interface, u32 set, const std::vector<ShaderRule> &rules, std::string &error);
Patched material_fragment(std::span<const u32> words,u32 set,FragmentMode mode,std::string &error,
                          const RainSample *rain=nullptr);
}
