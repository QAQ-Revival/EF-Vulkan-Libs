#pragma once
#include "graphics.h"
#include <optional>

namespace ef {
bool forwards_uv(std::span<const u32> words,u32 input,u32 output);
// Match a direct UV passthrough in a vertex-only override to the actual
// game interface. The adjacent normal remains a separate input.
std::optional<GraphicsSource> project_vertex_uv(const GraphicsSource &source,
    const Interface &vertex,const Interface &pixel,std::span<const u32> game,
    const VkPipelineVertexInputStateCreateInfo &input,const char **reason=nullptr);
}
