#pragma once
#include "efmi/shader_rule.h"
#include "shader.h"
#include "single_shadow.h"

namespace ef {
std::optional<std::string> pixel_inputs(const Interface &stage,std::span<const u32> words);
std::string shader_declarations(const Interface &stage,bool pixelInputs=false,std::span<const u32> code={});
struct TextureSample {
    u32 slot{},channels{};
};
std::vector<TextureSample> direct_samples(std::span<const u32> words,const Interface &ps);
bool direct_lod_copy(std::span<const u32> words,const Interface &ps);
bool translucent_lighting(const Interface &vs,const Interface &ps);
bool translucent_shadow(const Interface &vs,const Interface &ps);
// The depth and single-target passes of the legacy fade rules.
bool fade_family(const Interface &ps);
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
                                 std::span<const TextureSample> samples={},ShadowSample single={},
                                 std::span<const u32> pixelCode={});
} // namespace ef
