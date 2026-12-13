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
};
struct ShaderIssue {
    std::string name,reason;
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
    bool lodCopy{},compositePoint{};
    ShaderCommands commands;
};
} // namespace ef
