#include "variants.h"
#include "variant_build.h"
#include "custom_state.h"
#include "pipeline_recipe.h"
#include "vulkan/runtime_state.h"
#include "shader/vertex_passthrough.h"
#include <algorithm>

namespace ef::vk {
PipelineOverrides::~PipelineOverrides() {
    if (vs) api.DestroyShaderModule(rt->device,vs,nullptr);
    if (ps) api.DestroyShaderModule(rt->device,ps,nullptr);
}

std::shared_ptr<CustomPipeline> custom_pipeline(GraphicsPipeline &layout,const std::shared_ptr<const GraphicsPass> &pass,
                                               bool wide,const RecordedRaster &raster) {
    if (!pass) return {};
    bool invertY=false;
    if (!pass->vertex.empty() && layout.recipe) {
        const auto *view=layout.recipe->viewport(raster,layout.raster.viewport);
        // D3D clip +Y points to the top. A negative Vulkan viewport already
        // does this. An unknown dynamic value must not poison the cache.
        if (!view || !view->height) return {};
        invertY=view->height>0;
    }
    auto [it,created]=layout.custom.try_emplace(std::tuple{pass,wide,invertY});
    if (!created) return it->second;
    ++rt->metrics.customRejected;
    const char *uvProof=nullptr;
    // Report the first link attempt for this pipeline key, never per frame.
    auto reject=[&](GraphicsLink issue) -> std::shared_ptr<CustomPipeline> {
        if (rt->metrics.customRejected<=12) {
            rt->log<<"custom reject vs="<<std::hex<<layout.vs.fingerprint<<" ps="<<layout.ps.fingerprint
                   <<std::dec<<" reason="<<issue.failure;
            if (issue.slot!=UINT32_MAX) rt->log<<" slot="<<issue.slot;
            if (issue.required) rt->log<<" provided="<<issue.provided<<" required="<<issue.required;
            if (uvProof) {
                rt->log<<" uvProof="<<uvProof;
                auto formats=[](const char *name,const auto &io) {
                    rt->log<<name;
                    for (u32 i=0;i<io.size();++i) if (io[i]) rt->log<<i<<'.'<<io[i]<<',';
                };
                formats(" vsIn=",layout.vs.inputFormat);
                formats(" vsOut=",layout.vs.outputFormat);
                formats(" psIn=",layout.ps.inputFormat);
                const auto &v=*layout.recipe->snapshot.info.pVertexInputState;
                rt->log<<" attributes=";
                for (u32 i=0;i<std::min(16u,v.vertexAttributeDescriptionCount);++i) {
                    const auto &a=v.pVertexAttributeDescriptions[i];
                    rt->log<<a.location<<'.'<<a.binding<<'.'<<a.format<<'.'<<a.offset<<',';
                }
            }
            rt->log<<'\n';
        }
        return {};
    };
    if (!layout.recipe) return reject({"pipeline-snapshot"});
    Timing::Measure timer{rt->metrics.variantFirstUse,&rt->metrics.currentPipelines.firstUse};
    const auto set=layout.layout->extended?layout.layout->extras:0;
    PipelineOverrides edits;
    std::optional<GraphicsSource> projected;
    const Interface *vs=&layout.vs,*ps=&layout.ps;
    auto link=[&](const fs::path &file,VkShaderStageFlagBits stage,const Interface *&io,VkShaderModule &out) -> GraphicsLink {
        if (file.empty()) return {};
        const auto &compiled=graphics_source(rt->graphicsSources,file,stage,invertY);
        std::vector<u32> words;
        auto result=link_graphics(compiled,*io,set,words,edits.extra);
        if (stage==VK_SHADER_STAGE_VERTEX_BIT && pass->vertex_only() &&
            ((!result && std::string_view(result.failure)=="vertex-input") ||
             (result && !graphics_varyings(compiled.reflection,layout.ps)))) {
            const auto &recipe=*layout.recipe;
            const auto &src=recipe.snapshot.info;
            if (src.stageCount!=2 || !src.pStages || !src.pVertexInputState) return result;
            const auto index=src.pStages[0].stage==stage?0u:1u;
            if (src.pStages[index].stage!=stage || !recipe.sources[index]) return result;
            projected=project_vertex_uv(compiled,layout.vs,layout.ps,
                                        recipe.sources[index]->original,*src.pVertexInputState,&uvProof);
            if (projected) result=link_graphics(*projected,*io,set,words,edits.extra);
        }
        if (!result) return result;
        io=stage==VK_SHADER_STAGE_VERTEX_BIT && projected?&projected->reflection:&compiled.reflection;
        out=variant_module(words);
        if (!out) return {"shader-module"};
        return {};
    };
    if (auto result=link(pass->vertex,VK_SHADER_STAGE_VERTEX_BIT,vs,edits.vs);!result) return reject(result);
    if (auto result=link(pass->pixel,VK_SHADER_STAGE_FRAGMENT_BIT,ps,edits.ps);!result) return reject(result);
    if ((edits.vs || edits.ps) && ps->stage)
        if (auto result=graphics_varyings(*vs,*ps);!result) return reject(result);
    auto info=layout.recipe->snapshot.info;
    CustomState state;
    if (!state.apply(info,*pass,*ps,rt->independentBlend)) return reject({"state"});
    auto pipeline=std::make_shared<CustomPipeline>();
    pipeline->device=rt->device;
    pipeline->extra=edits.extra;
    pipeline->pipeline=build_variant(layout,info,nullptr,wide,nullptr,false,false,&edits);
    if (!pipeline->pipeline) return reject({"pipeline-create"});
    --rt->metrics.customRejected;
    return it->second=std::move(pipeline);
}
} // namespace ef::vk
