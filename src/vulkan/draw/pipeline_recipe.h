#pragma once
#include "vulkan/draw/pipeline_snapshot.h"
#include "vulkan/draw/state.h"

namespace ef::vk {
struct PipelineRecipe {
    PipelineSnapshot snapshot;
    std::shared_ptr<RenderPass> pass;
    std::array<std::shared_ptr<GraphicsShader>,2> sources;
    std::shared_ptr<GraphicsShader> depthFragment,depthVertex;
    std::optional<bool> forwardsMaskUV;
    std::optional<std::vector<u32>> normalProgram;
    bool depthTried{};
    const VkViewport *viewport(const RecordedRaster &recorded,RasterMode mode) const {
        const auto *vp=snapshot.info.pViewportState;
        return vp?recorded.viewport.get(mode,vp->viewportCount,vp->pViewports):nullptr;
    }
};
}
