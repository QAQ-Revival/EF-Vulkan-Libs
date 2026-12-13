#pragma once
#include "graphics.h"
#include <optional>

namespace ef {
// A vertex-only override can advertise an extra UV that goes straight to
// a spare interpolator. Never consume an adjacent normal as that UV.
std::optional<GraphicsSource> project_vertex_uv(const GraphicsSource &source,
    const Interface &vertex,const Interface &pixel,std::span<const u32> game,
    const VkPipelineVertexInputStateCreateInfo &input,const char **reason=nullptr);
}
