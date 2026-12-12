#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "shader/patch.h"
#include <algorithm>

namespace ef::vk {
VkResult VKAPI_CALL onCreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo *ci,const VkAllocationCallbacks *a,VkShaderModule *out) {
    auto result=api.CreateShaderModule(d,ci,a,out);
    if (result==VK_SUCCESS && d==active.load()) {
        try {
            auto reflected=ef::reflect({ci->pCode,ci->codeSize/4});
            std::unique_lock lock(rt->guard);
            const bool legacy=(reflected.outputs==3 || reflected.outputs==31) && !rt->scripts.shader_rules().empty();
            const bool glow=reflected.outputs==3 && rt->scripts.stats().nativeGlow;
            if ((legacy || glow) && rt->fxLayout)
                rt->desc.fragments[*out].original.assign(ci->pCode,ci->pCode+ci->codeSize/4);
            rt->desc.shaders[*out]=std::move(reflected);
        } catch (...) { ++rt->metrics.unavailable; }
    }
    return result;
}
void VKAPI_CALL onDestroyShaderModule(VkDevice d,VkShaderModule m,const VkAllocationCallbacks *a) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        auto it=rt->desc.fragments.find(m);
        if (it!=rt->desc.fragments.end()) {
            for (auto &[_,module]:it->second.variants) if (module) api.DestroyShaderModule(d,module,nullptr);
            rt->desc.fragments.erase(it);
        }
        rt->desc.shaders.erase(m);
    }
    api.DestroyShaderModule(d,m,a);
}
VkResult VKAPI_CALL onCreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkPipelineLayout *out) {
    auto result=api.CreatePipelineLayout(d,ci,a,out);
    if (result==VK_SUCCESS && d==active.load()) {
        auto clone=std::make_shared<PipelineLayout>();
        clone->d=d;
        if (api.CreatePipelineLayout(d,ci,nullptr,&clone->layout)==VK_SUCCESS) {
            if (rt->fxLayout && !ci->flags && ci->setLayoutCount && ci->setLayoutCount<rt->maxSets) {
                auto more=*ci;
                std::vector<VkDescriptorSetLayout> sets(ci->pSetLayouts,ci->pSetLayouts+ci->setLayoutCount);
                sets.push_back(rt->fxLayout);
                more.setLayoutCount=u32(sets.size());more.pSetLayouts=sets.data();
                clone->extras=ci->setLayoutCount;
                if (api.CreatePipelineLayout(d,&more,nullptr,&clone->extended)!=VK_SUCCESS) clone->extended=nullptr;
            }
            std::unique_lock lock(rt->guard);
            rt->layouts[*out]=clone;
        }
    }
    return result;
}
void VKAPI_CALL onDestroyPipelineLayout(VkDevice d,VkPipelineLayout layout,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->layouts.erase(layout);}
    api.DestroyPipelineLayout(d,layout,a);
}

static void make_fx_pipeline(const VkGraphicsPipelineCreateInfo &original,VkPipelineCache cache,
                      const GraphicsPipeline &layout,VkPipeline &out,bool native) {
    if (native ? (layout.ps.outputs!=3 || !rt->scripts.stats().nativeGlow) : rt->scripts.shader_rules().empty()) return;
    if (!layout.layout || !layout.layout->extended || (layout.ps.outputs!=3 && layout.ps.outputs!=31) ||
        !layout.perVertex[0] || !layout.perVertex[2] || (original.flags&VK_PIPELINE_CREATE_DERIVATIVE_BIT)) return;
    for(u32 i=0;i<original.stageCount;++i) {
        if (original.pStages[i].stage!=VK_SHADER_STAGE_FRAGMENT_BIT) continue;
        auto entry=rt->desc.fragments.find(original.pStages[i].module);
        if(entry==rt->desc.fragments.end()) return;
        auto &fragment=entry->second;
        auto [it,created]=fragment.variants.try_emplace(std::pair{layout.layout->extras,native});
        if (created) {
            std::string error;
            auto patch=[&] {
                Timing::Measure timer{rt->metrics.patchCost};
                if (native) return ef::glow_fragment(fragment.original,layout.layout->extras,error);
                return ef::patch_fragment(fragment.original,layout.ps,layout.layout->extras,
                                          rt->scripts.shader_rules(),error);
            }();
            if (patch.words.empty()) {
                if (!error.empty() && ++rt->metrics.patchFailed<=10)
                    rt->log<<(native?"Native glow: ":"ShaderRegex: ")<<error.substr(0,220)<<std::endl;
                return;
            }
            VkShaderModuleCreateInfo shader{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            shader.codeSize=patch.words.size()*4;shader.pCode=patch.words.data();
            if (api.CreateShaderModule(rt->device,&shader,nullptr,&it->second)!=VK_SUCCESS) {
                it->second=nullptr;return;
            }
            ++rt->metrics.patched;
        }
        if (!it->second) return;
        auto variant=original;
        auto stages=std::vector(original.pStages,original.pStages+original.stageCount);
        stages[i].module=it->second;
        variant.pStages=stages.data();
        variant.layout=layout.layout->extended;
        if (api.CreateGraphicsPipelines(rt->device,cache,1,&variant,nullptr,&out)!=VK_SUCCESS) out=nullptr;
        return;
    }
}

VkResult VKAPI_CALL onCreateGraphicsPipelines(VkDevice d, VkPipelineCache cache, u32 count,
        const VkGraphicsPipelineCreateInfo *info, const VkAllocationCallbacks *a, VkPipeline *out) {
    auto r = api.CreateGraphicsPipelines(d, cache, count, info, a, out);
    if (!track_meshes.load() || d != active.load() || r != VK_SUCCESS) return r;
    std::unique_lock lock(rt->guard);
    Timing::Measure setup{rt->metrics.graphicsSetup};
    for (u32 i = 0; i < count; ++i) {
        if (!out[i] || !info[i].pVertexInputState) continue;
        auto &input = *info[i].pVertexInputState;
        GraphicsPipeline layout{};
        const auto pass=rt->desc.passes.find(info[i].renderPass);
        if (pass!=rt->desc.passes.end() && info[i].subpass<pass->second.size())
            layout.targets=pass->second[info[i].subpass];
        if (const auto *depth=info[i].pDepthStencilState;depth && (!layout.targets.known || layout.targets.depth)) {
            layout.depthTest=depth->depthTestEnable;
            layout.depthWrite=depth->depthWriteEnable;
            layout.depthCompare=depth->depthCompareOp;
            layout.stencil=depth->stencilTestEnable;
        }
        auto li=rt->layouts.find(info[i].layout);
        if (li!=rt->layouts.end()) layout.layout=li->second;
        for (u32 stage=0;stage<info[i].stageCount;++stage) {
            auto &desc=info[i].pStages[stage];
            auto it=rt->desc.shaders.find(desc.module);
            if (it==rt->desc.shaders.end()) continue;
            if (desc.stage==VK_SHADER_STAGE_VERTEX_BIT) layout.vs=it->second;
            if (desc.stage==VK_SHADER_STAGE_FRAGMENT_BIT) layout.ps=it->second;
        }
        if (auto *dynamic = info[i].pDynamicState) {
            for (u32 k = 0; k < dynamic->dynamicStateCount; ++k) {
                auto s = dynamic->pDynamicStates[k];
                if (s==VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) layout.dynamicStride=true;
                if (s==VK_DYNAMIC_STATE_VERTEX_INPUT_EXT) layout.fixed=false;
                if (s==VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE) layout.dynamicDepth|=1u<<ef::SampledDepth::Test;
                if (s==VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE) layout.dynamicDepth|=1u<<ef::SampledDepth::Write;
                if (s==VK_DYNAMIC_STATE_DEPTH_COMPARE_OP) layout.dynamicDepth|=1u<<ef::SampledDepth::Compare;
                if (s==VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE) layout.dynamicDepth|=1u<<ef::SampledDepth::Stencil;
            }
        }
        for (u32 j = 0; j < input.vertexBindingDescriptionCount; ++j) {
            auto &b = input.pVertexBindingDescriptions[j];
            if (b.inputRate==VK_VERTEX_INPUT_RATE_INSTANCE) continue;
            if (b.binding>=layout.stride.size()) {layout.fixed=false;continue;}
            layout.perVertex[b.binding]=true;
            layout.stride[b.binding]=b.stride;
        }
        make_fx_pipeline(info[i],cache,layout,layout.fx,false);
        make_fx_pipeline(info[i],cache,layout,layout.glow,true);
        // Build the wider bone-index variant while the game still owns the
        // shader modules, render pass and the full pipeline create chain.
        if (layout.fixed && layout.perVertex[2] && input.vertexAttributeDescriptionCount) {
            auto attrs=std::vector(input.pVertexAttributeDescriptions,input.pVertexAttributeDescriptions+input.vertexAttributeDescriptionCount);
            bool change=false;
            for(auto &attr:attrs) if (attr.binding==2 && attr.format==VK_FORMAT_R8G8B8A8_UINT) {
                layout.blendOffset=attr.offset;
                attr.format=VK_FORMAT_R16G16B16A16_UINT;
                change=true;
            }
            if (change && !(info[i].flags&VK_PIPELINE_CREATE_DERIVATIVE_BIT)) {
                auto bindings=std::vector(input.pVertexBindingDescriptions,input.pVertexBindingDescriptions+input.vertexBindingDescriptionCount);
                for (auto &b:bindings) if (b.binding==2) b.stride=layout.stride[2]==4?8:16;
                auto vertex=input;
                vertex.pVertexBindingDescriptions=bindings.data();
                vertex.pVertexAttributeDescriptions=attrs.data();
                auto variant=info[i];
                variant.pVertexInputState=&vertex;
                api.CreateGraphicsPipelines(d,cache,1,&variant,nullptr,&layout.wide);
                if (layout.wide) {
                    make_fx_pipeline(variant,cache,layout,layout.wideFx,false);
                    make_fx_pipeline(variant,cache,layout,layout.wideGlow,true);
                }
            }
        }
        rt->pipelines[out[i]] = std::move(layout);
    }
    return r;
}
void VKAPI_CALL onDestroyPipeline(VkDevice d, VkPipeline p, const VkAllocationCallbacks *a) {
    if (track_meshes.load() && d == active.load()) {
        std::unique_lock lock(rt->guard);
        auto it=rt->pipelines.find(p);
        if (it!=rt->pipelines.end()) {
            it->second.release_variants(d);
            rt->pipelines.erase(it);
        }
    }
    api.DestroyPipeline(d, p, a);
}
} // namespace ef::vk
