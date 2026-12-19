#pragma once
#include <string>
#include <vector>
#include <optional>
#include <cstdint>

namespace ef {
struct MaskRule {
    std::uint32_t parameter{},lane{},slot{},location{},channel{};
    float value{},threshold{};
    bool operator==(const MaskRule &) const=default;
};
struct ShaderRule {
    struct Step {
        std::string search,replace;
        bool operator==(const Step &) const=default;
    };
    std::string name,pattern,temporaries,declarations;
    std::vector<Step> steps;
    std::optional<MaskRule> mask;
    bool operator==(const ShaderRule &) const=default;
};
struct ShaderCommands {
    std::uint32_t before{},after{};
    bool scaled{};
};
struct ShaderHooks {
    std::optional<float> vertex,pixel;
    std::vector<ShaderCommands> commands;
    // Every command waits for a scaled follow anchor.
    bool skipOnly{},scaledOnly{};
};
struct ShaderIssue {
    std::string name,reason;
};
struct FadeRule {
    enum Scope { Depth,Volume,Flat,Structured } scope{};
    std::uint32_t parameter{};
    int maskSwitch=-1,maskSlot=-1;
};
enum class SingleShadow { None,Diffuse,Discard };
struct NormalGate {
    std::uint32_t parameter{};
    float value{};
    std::string header;
};
struct SingleRule {
    SingleShadow role{};
    std::uint32_t when{},source{};
    int maskSwitch=-1,maskSlot=-1;
};
struct SampleCondition {
    unsigned firstMin{},firstMax{},channelsMin{},channelsMax{};
    int slot=-1;
};
struct VertexSignature {
    std::vector<unsigned> widths;
    std::vector<bool> indexed;
    bool allowMore{};
};
struct ShaderPredicate {
    std::string name;
    bool vertex{},pixel{};
    std::optional<float> filter;
    std::vector<std::string> patterns;
    std::vector<SampleCondition> samples;
    std::optional<VertexSignature> signature;
    struct Factor {float begin,end;};
    std::optional<Factor> factor;
    bool lodCopy{},compositePoint{},inputs{},materialScope{};
    std::optional<FadeRule> fade;
    std::optional<SingleRule> single;
    std::optional<NormalGate> normal;
    ShaderCommands commands;
};
} // namespace ef
