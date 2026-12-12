#pragma once
#include <string>
#include <vector>
#include <optional>
#include <cstdint>

namespace ef {
struct ShaderRule {
    struct Step { std::string search,replace; };
    std::string name,pattern,temporaries,declarations;
    std::vector<Step> steps;
};
struct ShaderCommands {
    std::uint32_t before{},after{};
};
struct SampleCondition {
    unsigned firstMin{},firstMax{},channelsMin{},channelsMax{};
    int slot=-1;
};
struct ShaderPredicate {
    std::string name;
    bool vertex{},pixel{};
    std::optional<float> filter;
    std::vector<std::string> patterns;
    std::vector<SampleCondition> samples;
    ShaderCommands commands;
};
} // namespace ef
