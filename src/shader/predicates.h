#pragma once
#include "efmi/shader_rule.h"
#include "shader.h"
#include "single_shadow.h"

namespace ef {
std::string shader_declarations(const Interface &stage,bool pixelInputs=false);
struct TextureSample {
    u32 slot{},channels{};
};
std::vector<TextureSample> direct_samples(std::span<const u32> words,const Interface &ps);
bool direct_lod_copy(std::span<const u32> words,const Interface &ps);
struct ShaderMatches {
    std::optional<float> vertex,pixel;
    std::optional<FadeRule> fade;
    std::optional<SingleRule> single;
    int shadowSlot=-1;
    std::vector<std::pair<u32,float>> normalChecks;
    std::vector<ShaderCommands> commands;
    bool compositePoint{};
};
ShaderMatches match_declarations(const Interface &vs,const Interface &ps,std::span<const ShaderPredicate> rules,
                                 std::span<const TextureSample> samples={},ShadowSample single={});
} // namespace ef
