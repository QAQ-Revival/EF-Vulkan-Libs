#pragma once
#include "vulkan/draw/pipeline_snapshot.h"
#include "vulkan/draw/state.h"

namespace ef::vk {
struct PipelineRecipe {
    PipelineSnapshot snapshot;
    std::shared_ptr<RenderPass> pass;
    std::array<std::shared_ptr<GraphicsShader>,2> sources;
};
}
