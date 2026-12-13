#include "constant_blend.h"
#include "pipeline_recipe.h"
#include "variant_build.h"
#include "shader/normal_gate.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
struct Source {
    const GraphicsPipeline::Variant *effect{};
    bool rain{};
};

// Match the pipeline actually bound by the normal material path. A request
// may have fallen back from a rain variant. Never re-enable it by inference.
bool select(const GraphicsPipeline &g,const BatchDraw &draw,Source &out) {
    auto noFade=[&](FragmentMode mode,bool rain) {
        auto found=g.noFade.find({mode,draw.wide,rain});
        return found!=g.noFade.end() && found->second==draw.pipeline;
    };
    if (!draw.extra) {
        if (draw.noFade) return draw.pipeline && noFade(FragmentMode::NoFade,false);
        return draw.wide?draw.pipeline && draw.pipeline==g.wide:!draw.pipeline;
    }
    if (!draw.pipeline) return false;
    for (auto v:{&g.masked,&g.glow,&g.rain,&g.script}) for (bool rain:{false,true}) {
        if (!v->enabled[rain]) continue;
        const auto &visible=g.visibleScripts[draw.wide];
        const bool selected=draw.noFade?(v==&g.script?
            visible && visible->pipeline==draw.pipeline:noFade(v->mode,rain)):v->get(draw.wide,rain)==draw.pipeline;
        if (!selected) continue;
        if (out.effect) return false;
        out={v,rain};
    }
    return out.effect!=nullptr;
}

// All pointers below are live through the synchronous pipeline creation.
// Neither the game snapshot nor the base material pipeline is modified.
struct BlendState {
    VkPipelineColorBlendStateCreateInfo color{};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    std::vector<VkPipelineColorBlendAttachmentState> attachments;
    std::vector<VkDynamicState> states;

    bool apply(VkGraphicsPipelineCreateInfo &info,const GraphicsPipeline &g) {
        if (!info.pColorBlendState || !api.GetPhysicalDeviceFormatProperties || !rt->physical) return false;
        color=*info.pColorBlendState;
        if (color.pNext || color.logicOpEnable || !color.pAttachments || !color.attachmentCount ||
            color.attachmentCount>8) return false;
        if (info.pDynamicState) {
            dynamic=*info.pDynamicState;
            if (dynamic.pNext || (dynamic.dynamicStateCount && !dynamic.pDynamicStates)) return false;
            for (u32 i=0;i<dynamic.dynamicStateCount;++i) {
                auto state=dynamic.pDynamicStates[i];
                if (state==VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT || state==VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT ||
                    state==VK_DYNAMIC_STATE_COLOR_BLEND_ADVANCED_EXT || state==VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT ||
                    state==VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT) return false;
                states.push_back(state);
            }
        }
        const bool existing=std::find(states.begin(),states.end(),VK_DYNAMIC_STATE_BLEND_CONSTANTS)!=states.end();
        if (existing!=g.dynamicBlend) return false;
        if (!existing) states.push_back(VK_DYNAMIC_STATE_BLEND_CONSTANTS);
        const auto *rendering=static_cast<const VkPipelineRenderingCreateInfo *>(info.pNext);
        if (info.renderPass) {
            if (!g.targets.known || !g.targets.colors) return false;
        } else if (!rendering || rendering->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
                   rendering->colorAttachmentCount!=color.attachmentCount || !rendering->pColorAttachmentFormats) return false;
        attachments.assign(color.pAttachments,color.pAttachments+color.attachmentCount);
        bool written=false;
        for (u32 i=0;i<color.attachmentCount;++i) {
            auto &a=attachments[i];
            const bool attached=info.renderPass?(g.targets.colors&(1u<<i))!=0:
                rendering->pColorAttachmentFormats[i]!=VK_FORMAT_UNDEFINED;
            if (attached) {
                const auto format=info.renderPass?g.targets.slots[i].native:rendering->pColorAttachmentFormats[i];
                if (format==VK_FORMAT_UNDEFINED) return false;
                VkFormatProperties properties{};
                api.GetPhysicalDeviceFormatProperties(rt->physical,format,&properties);
                if (!(properties.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) return false;
                written|=a.colorWriteMask!=0;
            }
            // DX11 unindexed ADD applies to every target. Alpha defaults to
            // source replacement. Preserve the game's existing write masks.
            a.blendEnable=VK_TRUE;
            a.srcColorBlendFactor=VK_BLEND_FACTOR_CONSTANT_COLOR;
            a.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
            a.colorBlendOp=a.alphaBlendOp=VK_BLEND_OP_ADD;
            a.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
            if (!rt->independentBlend && a.colorWriteMask!=attachments.front().colorWriteMask) return false;
        }
        if (!written) return false;
        dynamic.dynamicStateCount=u32(states.size());dynamic.pDynamicStates=states.data();
        color.pAttachments=attachments.data();
        info.pDynamicState=&dynamic;info.pColorBlendState=&color;
        return true;
    }
};
}

static const std::vector<u32> *normal_program(GraphicsPipeline &g) {
    if (!g.recipe) return nullptr;
    auto &recipe=*g.recipe;
    if (!recipe.normalProgram) {
        auto &result=recipe.normalProgram.emplace();
        const auto &info=recipe.snapshot.info;
        for (u32 i=0;i<info.stageCount;++i) {
            const auto &s=info.pStages[i];
            if (s.stage!=VK_SHADER_STAGE_VERTEX_BIT || !recipe.sources[i] || s.pSpecializationInfo ||
                !s.pName || std::string_view(s.pName)!="main") continue;
            result=smooth_normal(recipe.sources[i]->original,g.vs);
            break;
        }
    }
    return recipe.normalProgram->empty()?nullptr:&*recipe.normalProgram;
}

static bool prepare_state(VkCommandBuffer cmd,const CommandState &s,GraphicsPipeline &g,
                          const Packet &packet,BatchDraw &draw,bool blend) {
    const auto *normal=packet.smoothNormal?normal_program(g):nullptr;
    if (!blend && !normal) return true;
    // No command should be emitted when the original dynamic value is
    // unknown, or when a pending setter would be lost on a static rebind.
    if (!s.pipeline || !g.recipe || !g.layout || !(draw.extra?g.layout->extended:g.layout->layout) ||
        !api.CmdBindPipeline) return false;
    if (blend && (!packet.blendConstants || !packet.graphics || !packet.graphics->blendExpressions ||
        !api.CmdSetBlendConstants || g.dynamicBlend!=s.blendConstants.has_value())) return false;
    Source source;
    if (!select(g,draw,source)) return false;
    const auto base=draw.pipeline;
    auto &cache=normal?(blend?g.normalBlends:g.normals):g.blends;
    auto found=std::find_if(cache.begin(),cache.end(),[base](const auto &item){return item.first==base;});
    if (found==cache.end()) {
        auto &slot=cache.emplace_back(base,nullptr);
        ++rt->metrics.customRejected;
        Timing::Measure timer{rt->metrics.variantFirstUse,&rt->metrics.currentPipelines.firstUse};
        auto info=g.recipe->snapshot.info;
        BlendState state;
        if (blend && !state.apply(info,g)) return false;
        auto owner=std::make_shared<CustomPipeline>();
        owner->device=rt->device;
        PipelineOverrides edits;
        if (normal && !(edits.vs=variant_module(*normal))) return false;
        owner->pipeline=build_variant(g,info,nullptr,draw.wide,source.effect,source.rain,draw.noFade,&edits);
        if (!owner->pipeline) return false;
        --rt->metrics.customRejected;
        slot.second=std::move(owner);
        found=std::prev(cache.end());
    }
    if (!found->second) return false;
    rt->recordings[cmd].pins.push_back(found->second);
    draw.pipeline=found->second->pipeline;
    if (blend) draw.blendConstants=packet.blendConstants;
    return true;
}

bool prepare_blend(VkCommandBuffer cmd,const CommandState &s,GraphicsPipeline &g,
                   const Packet &packet,BatchDraw &draw) {
    return prepare_state(cmd,s,g,packet,draw,true);
}

void apply_normal(VkCommandBuffer cmd,const CommandState &s,GraphicsPipeline &g,
                  const Packet &packet,BatchDraw &draw) {
    // A rejected vertex proof or unavailable variant must leave the
    // already prepared mesh and material intact.
    prepare_state(cmd,s,g,packet,draw,false);
}
}
