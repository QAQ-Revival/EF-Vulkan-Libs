#include "replay.h"
#include <algorithm>
#include <cmath>

namespace ef::ttl {
namespace {
u32 bytesOf(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SNORM: case VK_FORMAT_R16G16_SFLOAT:
    case VK_FORMAT_R16G16_UNORM: case VK_FORMAT_R32_SFLOAT: return 4;
    case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R32G32_SFLOAT: return 8;
    case VK_FORMAT_R32G32B32_SFLOAT: return 12;
    case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
    default: return 0;
    }
}
}

bool ReplayInput::operator==(const ReplayInput &b) const {
    return front==b.front && flip==b.flip && extent.width==b.extent.width && extent.height==b.extent.height &&
        std::equal(bindings.begin(),bindings.end(),b.bindings.begin(),b.bindings.end(),[](auto &x,auto &y) {
            return x.binding==y.binding && x.stride==y.stride && x.inputRate==y.inputRate;
        }) && std::equal(attributes.begin(),attributes.end(),b.attributes.begin(),b.attributes.end(),[](auto &x,auto &y) {
            return x.binding==y.binding && x.location==y.location && x.offset==y.offset && x.format==y.format;
        });
}

VkPipelineVertexInputStateCreateInfo ReplayInput::view() const & {
    VkPipelineVertexInputStateCreateInfo v{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    v.pVertexBindingDescriptions=bindings.data();v.vertexBindingDescriptionCount=u32(bindings.size());
    v.pVertexAttributeDescriptions=attributes.data();v.vertexAttributeDescriptionCount=u32(attributes.size());
    return v;
}

std::optional<ReplayInput> ReplayInput::from(const vk::PipelineSnapshot &snapshot,const vk::GraphicsPipeline &g,
                                           const vk::CommandState &s,const vk::BatchDraw &draw) {
    const auto &p=snapshot.info;
    if (!g.fixed || g.dynamicDepth || g.vs.complexIO || g.ps.complexIO || g.vs.drawIndex || g.ps.drawIndex ||
        p.stageCount!=2 || !p.pStages || !p.pRasterizationState || !p.pViewportState ||
        !p.pVertexInputState || !p.pInputAssemblyState || !p.pMultisampleState || p.pTessellationState ||
        p.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
        p.pInputAssemblyState->primitiveRestartEnable || p.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT ||
        p.pMultisampleState->alphaToCoverageEnable || p.pMultisampleState->sampleShadingEnable ||
        p.pMultisampleState->alphaToOneEnable ||
        (p.pMultisampleState->pSampleMask && !(p.pMultisampleState->pSampleMask[0]&1))) return {};
    const auto *c=p.pColorBlendState;
    if (!c || c->logicOpEnable || !c->attachmentCount || c->attachmentCount>2 || !c->pAttachments ||
        c->pAttachments[0].blendEnable || (c->pAttachments[0].colorWriteMask&7)!=7) return {};
    if (auto z=p.pDepthStencilState;z && (z->stencilTestEnable || z->depthBoundsTestEnable)) return {};
    if (p.pNext) {
        auto rendering=static_cast<const VkPipelineRenderingCreateInfo *>(p.pNext);
        if (rendering->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
            rendering->pNext || rendering->viewMask) return {};
    }
    VkShaderStageFlags stages=0;
    for (u32 i=0;i<p.stageCount;++i) {
        const auto &stage=p.pStages[i];
        if (!stage.pName || std::string_view(stage.pName)!="main" || stage.flags ||
            stage.pNext || stage.pSpecializationInfo) return {};
        stages|=stage.stage;
    }
    if (stages!=(VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT)) return {};
    bool dynamic=false;
    vk::RasterRequirements required;
    if (auto states=p.pDynamicState) for (u32 i=0;i<states->dynamicStateCount;++i) {
        if (required.add(states->pDynamicStates[i])) continue;
        if (states->pDynamicStates[i]!=VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) return {};
        dynamic=true;
    }
    if (dynamic!=g.dynamicStride) return {};
    const auto &r=*p.pRasterizationState;
    if (r.depthBiasEnable || r.depthClampEnable || r.rasterizerDiscardEnable ||
        r.polygonMode!=VK_POLYGON_MODE_FILL || r.cullMode==VK_CULL_MODE_FRONT_AND_BACK) return {};
    const auto &vp=*p.pViewportState;
    auto viewport=s.raster.viewport.get(required.viewport,vp.viewportCount,vp.pViewports);
    auto scissor=s.raster.scissor.get(required.scissor,vp.scissorCount,vp.pScissors);
    if (!viewport || !scissor) return {};
    const auto &v=*viewport;
    const auto &box=*scissor;
    if (box.offset.x || box.offset.y || !box.extent.width || !box.extent.height ||
        v.width!=float(box.extent.width) || std::abs(v.height)!=float(box.extent.height) ||
        v.x!=0 || v.y!=(v.height<0?-v.height:0.f) || v.minDepth!=0 || v.maxDepth!=1) return {};
    const auto &input=*p.pVertexInputState;
    if (!input.vertexBindingDescriptionCount || !input.vertexAttributeDescriptionCount ||
        !input.pVertexBindingDescriptions || !input.pVertexAttributeDescriptions) return {};
    ReplayInput out;
    out.flip=v.height<0;out.extent=box.extent;out.front=r.frontFace;
    out.bindings.assign(input.pVertexBindingDescriptions,input.pVertexBindingDescriptions+input.vertexBindingDescriptionCount);
    out.attributes.assign(input.pVertexAttributeDescriptions,input.pVertexAttributeDescriptions+input.vertexAttributeDescriptionCount);
    std::array<u32,16> strides{};
    for (auto &b:out.bindings) {
        const auto j=b.binding;
        if (j>=strides.size() || strides[j] || !g.perVertex[j] ||
            b.inputRate!=VK_VERTEX_INPUT_RATE_VERTEX || g.stride[j]!=b.stride) return {};
        if (dynamic) {
            if (!s.dynamicStride[j]) return {};
            auto stride=draw.stride[j]?draw.stride[j]:s.strides[j];
            if (!stride || stride>UINT32_MAX) return {};
            b.stride=u32(stride);
        } else {
            if (draw.stride[j]) return {};
            if (j==2 && draw.wide) b.stride=b.stride==4?8:16;
        }
        if (!b.stride) return {};
        strides[j]=b.stride;
    }
    unsigned converted=0;
    for (auto &a:out.attributes) {
        if (a.binding>=strides.size() || !strides[a.binding] || a.offset>=strides[a.binding]) return {};
        if (draw.wide && a.binding==2 && a.format==VK_FORMAT_R8G8B8A8_UINT) {
            if (a.offset!=g.blendOffset || a.location>=g.vs.inputFormat.size() ||
                g.vs.inputFormat[a.location]!=VK_FORMAT_R32G32B32A32_UINT) return {};
            a.format=VK_FORMAT_R16G16B16A16_UINT;
            ++converted;
        }
        if (!bytesOf(a.format) || bytesOf(a.format)>strides[a.binding]-a.offset) return {};
    }
    if (draw.wide && (converted!=1 || !draw.vb[2].buffer)) return {};
    return out;
}
}
