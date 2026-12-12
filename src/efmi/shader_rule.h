#pragma once
#include <string>
#include <vector>

namespace ef {
struct ShaderRule {
    struct Step { std::string search,replace; };
    std::string name,pattern,temporaries,declarations;
    std::vector<Step> steps;
};
} // namespace ef
