#pragma once
#include "shader.h"
#include <map>
#include <tuple>

namespace ef {
struct GraphicsSource {
    std::vector<u32> words;
    Interface reflection;
};
using GraphicsSources=std::map<std::tuple<std::filesystem::path,VkShaderStageFlagBits,bool>,GraphicsSource>;
const GraphicsSource &graphics_source(GraphicsSources &cache,const std::filesystem::path &file,
                                      VkShaderStageFlagBits stage,bool invertY=false);
struct GraphicsLink {
    const char *failure{};
    u32 slot=UINT32_MAX;
    VkFormat provided{},required{};
    explicit operator bool() const { return !failure; }
};
GraphicsLink link_graphics(const GraphicsSource &shader,const Interface &base,u32 extraSet,
                           std::vector<u32> &words,u32 &usesExtra);
GraphicsLink graphics_varyings(const Interface &vs,const Interface &ps);
} // namespace ef
