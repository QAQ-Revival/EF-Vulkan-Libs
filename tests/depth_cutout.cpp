#include "vulkan/runtime_state.h"
#include "vulkan/draw/depth_cutout.h"
#include "vulkan/draw/variants.h"
#include "vulkan/draw/pipeline_recipe.h"
#include "shader/depth_uv.h"
#include "shader/fragment.h"
#include <spirv/unified1/spirv.h>
#include <iostream>

using namespace ef;
using namespace ef::vk;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)
namespace {
template<class T> T handle(uintptr_t n) {return reinterpret_cast<T>(n);}
u32 kills(std::span<const u32> words) {
    u32 sum=0;
    for (size_t i=5;i<words.size();i+=words[i]>>16) sum+=(words[i]&65535)==SpvOpKill;
    return sum;
}
u32 pipelines{},discards{};
bool bad{};
}

int main() {
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();
    api.CreateShaderModule=[](VkDevice,const VkShaderModuleCreateInfo *ci,const VkAllocationCallbacks *,VkShaderModule *out) {
        auto words=std::span(ci->pCode,ci->codeSize/4);
        auto io=reflect(words);
        if (io.stage==VK_SHADER_STAGE_FRAGMENT_BIT) {
            if (!io.uv0 || io.outputs) bad=true;
            discards=kills(words);
        }
        *out=handle<VkShaderModule>(io.stage);
        return VK_SUCCESS;
    };
    api.CreateGraphicsPipelines=[](VkDevice,VkPipelineCache,u32 n,const VkGraphicsPipelineCreateInfo *info,
                                  const VkAllocationCallbacks *,VkPipeline *out) {
        if (n!=1 || info->stageCount!=2 || info->layout!=handle<VkPipelineLayout>(2) ||
            info->pStages[0].module!=handle<VkShaderModule>(VK_SHADER_STAGE_VERTEX_BIT) ||
            info->pStages[1].module!=handle<VkShaderModule>(VK_SHADER_STAGE_FRAGMENT_BIT)) bad=true;
        *out=handle<VkPipeline>(++pipelines);
        return VK_SUCCESS;
    };
    api.DestroyShaderModule=[](VkDevice,VkShaderModule,const VkAllocationCallbacks *){};
    api.DestroyPipeline=[](VkDevice,VkPipeline,const VkAllocationCallbacks *){};
    api.DestroyPipelineLayout=[](VkDevice,VkPipelineLayout,const VkAllocationCallbacks *){};
    auto compile=[](VkShaderStageFlagBits stage,const char *hlsl) {
        std::string error;
        auto s=std::make_shared<GraphicsShader>();
        s->original=compile_hlsl(hlsl,stage,error,false);
        if (s->original.empty()) std::cerr<<error;
        return s;
    };
    auto vertex=compile(VK_SHADER_STAGE_VERTEX_BIT,R"(
        void main(float3 p:POSITION,float2 tex:TEXCOORD0,uint i:SV_InstanceID,
            out float4 pos:SV_Position,out float2 uv:TEXCOORD0,[[vk::location(5)]] out uint id:TEXCOORD5) {
            pos=float4(p,1);uv=tex;id=i;
        })");
    auto colour=compile(VK_SHADER_STAGE_FRAGMENT_BIT,R"(
        Texture2D<float4> image:register(t0);
        SamplerState sampler0:register(s0);
        float4 main(float2 uv:TEXCOORD0):SV_Target0 {return image.Sample(sampler0,uv);}
    )");
    auto plain=compile(VK_SHADER_STAGE_FRAGMENT_BIT,"float4 main(float2 uv:TEXCOORD0):SV_Target {return uv.xyxy;}");
    auto depth=compile(VK_SHADER_STAGE_FRAGMENT_BIT,R"(
        void main([[vk::location(5)]] uint id:TEXCOORD5) {if (id==4) discard;}
    )");
    CHECK(!vertex->original.empty() && !colour->original.empty() && !plain->original.empty() && !depth->original.empty());
    CHECK(!samples_uv0(plain->original,reflect(plain->original)));
    CHECK(samples_uv0(colour->original,reflect(colour->original)));
    std::array<VkPipelineShaderStageCreateInfo,2> stages{};
    for (auto &s:stages) s.pName="main";
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;
    stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkVertexInputBindingDescription binding{0,20,VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attributes[]={{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,0,VK_FORMAT_R32G32_SFLOAT,12}};
    input.vertexAttributeDescriptionCount=2;input.pVertexAttributeDescriptions=attributes;
    input.vertexBindingDescriptionCount=1;input.pVertexBindingDescriptions=&binding;
    auto make=[&](std::shared_ptr<GraphicsShader> ps) {
        GraphicsPipeline g;
        g.vs=reflect(vertex->original);g.vs.fingerprint=17;
        g.perVertex[0]=g.perVertex[2]=true;
        g.layout=std::make_shared<PipelineLayout>();g.layout->extended=handle<VkPipelineLayout>(2);g.layout->extras=4;
        g.recipe=std::make_shared<PipelineRecipe>();
        g.recipe->sources={vertex,ps};
        auto &snapshot=g.recipe->snapshot;
        snapshot.info.stageCount=ps?2:1;
        snapshot.info.pStages=stages.data();
        snapshot.info.pVertexInputState=&input;
        g.pixelSource=ps;
        if (ps) g.ps=reflect(ps->original);
        return g;
    };
    auto g=make(depth);
    prepare_depth_cutout(g);
    CHECK(!g.masked.enabled[0]);
    remember_uv_source(make(plain));
    prepare_depth_cutout(g);
    CHECK(!g.masked.enabled[0]);
    auto peer=make(colour);
    remember_uv_source(peer);
    auto mismatch=make(depth);
    mismatch.recipe->sources[0]=plain;
    prepare_depth_cutout(mismatch);
    CHECK(!mismatch.masked.enabled[0]);
    auto changed=make(depth);
    auto alt=input;
    VkVertexInputBindingDescription shorter{0,16,VK_VERTEX_INPUT_RATE_VERTEX};
    alt.pVertexBindingDescriptions=&shorter;
    changed.recipe->snapshot.info.pVertexInputState=&alt;
    prepare_depth_cutout(changed);
    CHECK(!changed.masked.enabled[0]);
    const auto original=depth->original;
    prepare_depth_cutout(g);
    CHECK(g.masked.enabled[0] && !g.ps.uv0 && !g.pixelSource->effects);
    CHECK(effect_pipeline(g,g.masked,false,false) && !bad && pipelines==1 && discards==2);
    CHECK(effect_pipeline(g,g.masked,false,false) && pipelines==1 && depth->original==original);
    CHECK(reflect(g.recipe->depthFragment->original).inputFormat[5]==g.ps.inputFormat[5]);
    auto pure=make(nullptr);
    prepare_depth_cutout(pure);
    CHECK(pure.masked.enabled[0] && effect_pipeline(pure,pure.masked,false,false) && !bad);
    CHECK(pipelines==2 && discards==1 && pure.recipe->snapshot.info.stageCount==1);
    pure.shadow.enabled[0]=true;
    CHECK(effect_pipeline(pure,pure.shadow,false,false) && discards==1 && !bad);
    auto fading=compile(VK_SHADER_STAGE_FRAGMENT_BIT,R"(
        void main(float4 position:SV_Position,[[vk::location(5)]] uint id:TEXCOORD5) {
            if (position.x<float(id)) discard;
        }
    )");
    auto shadow=make(fading);
    shadow.translucentShadow=true;
    forget_uv_source(peer);
    prepare_depth_cutout(shadow);
    CHECK(shadow.recipe->depthFragment);
    shadow.shadow.enabled[0]=true;
    CHECK(effect_pipeline(shadow,shadow.shadow,false,false) && discards==2 && !bad);
    shadow.release_variants(nullptr);
    auto forced=compile(VK_SHADER_STAGE_FRAGMENT_BIT,R"(
        [earlydepthstencil] void main([[vk::location(5)]] uint id:TEXCOORD5) {if (id==4) discard;}
    )");
    CHECK(!forced->original.empty() && depth_fragment_input(g.vs,forced->original,4).empty());
    CHECK(depth_fragment_input(g.vs,colour->original,4).empty());
    CHECK(rt->desc.uvSources.empty());
    g.release_variants(nullptr);pure.release_variants(nullptr);
    rt=nullptr;
}
