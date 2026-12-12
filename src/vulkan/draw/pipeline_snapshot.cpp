#include "pipeline_snapshot.h"
#include <algorithm>

namespace ef::vk {
namespace {
template<class T>
bool copy_array(std::vector<T> &storage,const T *&pointer,size_t count) {
    if (!count) {pointer=nullptr;return true;}
    if (!pointer) return false;
    storage.assign(pointer,pointer+count);
    pointer=storage.data();
    return true;
}
template<class T>
bool copy_state(T &storage,const T *&pointer) {
    if (!pointer) return true;
    if (pointer->pNext) return false;
    storage=*pointer;
    pointer=&storage;
    return true;
}
}

bool PipelineSnapshot::uses(VkDynamicState state) const {
    return std::find(states.begin(),states.end(),state)!=states.end();
}

bool PipelineSnapshot::capture(const VkGraphicsPipelineCreateInfo &src,VkRenderPass pass,bool colors,bool z) {
    if (!src.stageCount || src.stageCount>stages.size() || !src.pStages ||
        !src.pVertexInputState || !src.pRasterizationState || src.pRasterizationState->rasterizerDiscardEnable ||
        (src.flags & (VK_PIPELINE_CREATE_DERIVATIVE_BIT|VK_PIPELINE_CREATE_LIBRARY_BIT_KHR)) ||
        (src.renderPass && !pass)) return false;
    info=src;
    info.pNext=nullptr;
    info.renderPass=pass;
    info.layout=nullptr;
    info.basePipelineHandle=nullptr;
    info.basePipelineIndex=-1;
    info.pTessellationState=nullptr;
    // Creation feedback writes into caller storage. Never reuse that storage
    // on a later draw. Unknown extension chains stay on the immediate path.
    for (auto p=static_cast<const VkBaseInStructure *>(src.pNext);p;p=p->pNext) {
        if (p->sType==VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO) continue;
        if (p->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) return false;
        if (pass) continue;
        rendering=*reinterpret_cast<const VkPipelineRenderingCreateInfo *>(p);
        if (!copy_array(formats,rendering.pColorAttachmentFormats,rendering.colorAttachmentCount)) return false;
        rendering.pNext=nullptr;
        info.pNext=&rendering;
        colors=rendering.colorAttachmentCount!=0;
        z=rendering.depthAttachmentFormat!=VK_FORMAT_UNDEFINED || rendering.stencilAttachmentFormat!=VK_FORMAT_UNDEFINED;
    }
    if (!pass && !info.pNext) return false;

    for (uint32_t i=0;i<src.stageCount;++i) {
        auto &s=stages[i];
        s=src.pStages[i];
        if (s.pNext || !s.pName || !s.module ||
            (s.stage!=VK_SHADER_STAGE_VERTEX_BIT && s.stage!=VK_SHADER_STAGE_FRAGMENT_BIT)) return false;
        s.module=nullptr;
        auto &owner=data[i];
        owner.entry=s.pName;
        s.pName=owner.entry.c_str();
        if (!s.pSpecializationInfo) continue;
        auto &constants=owner.constants;
        constants=*s.pSpecializationInfo;
        if (!copy_array(owner.map,constants.pMapEntries,constants.mapEntryCount)) return false;
        auto bytes=static_cast<const uint8_t *>(constants.pData);
        if (!copy_array(owner.bytes,bytes,constants.dataSize)) return false;
        constants.pData=bytes;
        s.pSpecializationInfo=&constants;
    }
    info.pStages=stages.data();

    if (!copy_state(dynamic,info.pDynamicState) ||
        !copy_array(states,dynamic.pDynamicStates,dynamic.dynamicStateCount) ||
        uses(VK_DYNAMIC_STATE_VERTEX_INPUT_EXT) ||
        !copy_state(vertex,info.pVertexInputState) ||
        !copy_array(bindings,vertex.pVertexBindingDescriptions,vertex.vertexBindingDescriptionCount) ||
        !copy_array(attributes,vertex.pVertexAttributeDescriptions,vertex.vertexAttributeDescriptionCount) ||
        !copy_state(assembly,info.pInputAssemblyState) ||
        !copy_state(raster,info.pRasterizationState) ||
        !copy_state(viewport,info.pViewportState) ||
        !copy_state(samples,info.pMultisampleState)) return false;
    // Ignored dynamic fields may contain inaccessible caller pointers.
    if (uses(VK_DYNAMIC_STATE_VIEWPORT) || uses(VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT)) viewport.pViewports=nullptr;
    else if (!copy_array(viewports,viewport.pViewports,viewport.viewportCount)) return false;
    if (uses(VK_DYNAMIC_STATE_SCISSOR) || uses(VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT)) viewport.pScissors=nullptr;
    else if (!copy_array(scissors,viewport.pScissors,viewport.scissorCount)) return false;
    if (uses(VK_DYNAMIC_STATE_SAMPLE_MASK_EXT)) samples.pSampleMask=nullptr;
    if (samples.pSampleMask) {
        const auto count=(uint32_t(samples.rasterizationSamples)+31)/32;
        if (!count || count>mask.size()) return false;
        std::copy_n(samples.pSampleMask,count,mask.begin());
        samples.pSampleMask=mask.data();
    }
    if (!z) info.pDepthStencilState=nullptr;
    if (!colors) info.pColorBlendState=nullptr;
    if (!copy_state(depth,info.pDepthStencilState) || !copy_state(blend,info.pColorBlendState)) return false;
    if (uses(VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT) && uses(VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT) &&
        uses(VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT)) return false;
    return copy_array(attachments,blend.pAttachments,blend.attachmentCount);
}
} // namespace ef::vk
