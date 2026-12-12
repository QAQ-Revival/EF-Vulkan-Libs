#pragma once
#include "shader.h"
#include <map>

namespace ef {
struct GraphicsSource {
    std::vector<u32> words;
    Interface reflection;
};
using GraphicsSources=std::map<std::pair<std::filesystem::path,VkShaderStageFlagBits>,GraphicsSource>;
const GraphicsSource &graphics_source(GraphicsSources &cache,const std::filesystem::path &file,VkShaderStageFlagBits stage);
bool link_graphics(const GraphicsSource &shader,const Interface &base,u32 extraSet,
                   std::vector<u32> &words,u32 &usesExtra);
bool graphics_varyings(const Interface &vs,const Interface &ps);
} // namespace ef
