#include "restore_trace.h"

namespace ef::vk {
RestorePipeline RestorePipeline::inspect(const VkGraphicsPipelineCreateInfo &p,std::uint64_t id) {
    RestorePipeline out;
    if (!id || p.stageCount!=2 || !p.pStages || p.pTessellationState ||
        (p.flags&(VK_PIPELINE_CREATE_LIBRARY_BIT_KHR|VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT))) return {};
    for (auto chain=static_cast<const VkBaseInStructure *>(p.pNext);chain;chain=chain->pNext) {
        if (chain->sType==VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO) continue;
        if (chain->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
            reinterpret_cast<const VkPipelineRenderingCreateInfo *>(chain)->viewMask) return {};
    }
    if ((p.pStages[0].stage|p.pStages[1].stage)!=(VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT))
        return {};
    if (auto d=p.pDynamicState) {
        if (d->pNext || (d->dynamicStateCount && !d->pDynamicStates)) return {};
        for (std::uint32_t i=0;i<d->dynamicStateCount;++i) {
            if (out.raster.add(d->pDynamicStates[i])) continue;
            if (d->pDynamicStates[i]==VK_DYNAMIC_STATE_BLEND_CONSTANTS) {out.blend=true;continue;}
            if (d->pDynamicStates[i]!=VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) return {};
            out.stride=true;
        }
    }
    if (!p.pInputAssemblyState || !p.pVertexInputState || !p.pViewportState ||
        !p.pRasterizationState || p.pRasterizationState->rasterizerDiscardEnable ||
        p.pInputAssemblyState->pNext || p.pVertexInputState->pNext || p.pViewportState->pNext ||
        p.pRasterizationState->pNext) return {};
    if ((out.raster.viewport==RasterMode::Fixed && !p.pViewportState->pViewports) ||
        (out.raster.scissor==RasterMode::Fixed && !p.pViewportState->pScissors)) return {};
    auto one=[](RasterMode mode,std::uint32_t count) {return count==(mode==RasterMode::WithCount?0u:1u);};
    if (!one(out.raster.viewport,p.pViewportState->viewportCount) ||
        !one(out.raster.scissor,p.pViewportState->scissorCount)) return {};
    out.topology=p.pInputAssemblyState->topology;
    if (out.topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST &&
        out.topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) return {};
    const auto &v=*p.pVertexInputState;
    if (v.vertexBindingDescriptionCount && !v.pVertexBindingDescriptions) return {};
    for (std::uint32_t i=0;i<v.vertexBindingDescriptionCount;++i) {
        auto slot=v.pVertexBindingDescriptions[i].binding;
        if (slot>=16 || (out.vertices&(1u<<slot))) return {};
        out.vertices|=1u<<slot;
    }
    out.serial=id;
    return out;
}
}
