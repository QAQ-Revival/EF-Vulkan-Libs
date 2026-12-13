#include "blend_case.h"
#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "vulkan/draw/constant_blend.h"
#include "vulkan/draw/pipeline_recipe.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace ef::vk;
using ef::u32;
using Color=std::array<float,4>;
#define CHECK(x) do {if (!(x)) throw std::runtime_error(#x);} while (false)
template<class T> T handle(uintptr_t value) {return reinterpret_cast<T>(value);}
const auto game=handle<VkPipeline>(1),masked=handle<VkPipeline>(2),blend=handle<VkPipeline>(3);
const auto set=handle<VkDescriptorSet>(9);
const auto command=handle<VkCommandBuffer>(10);
constexpr Color prior{.5f,.125f,.375f,.875f};
struct {
    VkPipeline bound{};
    Color value{},result{};
    u32 built{},destroyed{},drawn{},changes{},sets{};
    bool originalDynamic{},allow=true,plain{};
} spy;

VkResult VKAPI_CALL make(VkDevice,VkPipelineCache,u32 n,const VkGraphicsPipelineCreateInfo *info,
                         const VkAllocationCallbacks *,VkPipeline *out) {
    CHECK(n==1 && info->stageCount==2);
    CHECK(info->layout==handle<VkPipelineLayout>(spy.plain?8:4));
    CHECK(info->pStages[1].module==handle<VkShaderModule>(spy.plain?7:6));
    CHECK(info->pDynamicState->dynamicStateCount==2);
    CHECK(info->pDynamicState->pDynamicStates[0]==VK_DYNAMIC_STATE_VIEWPORT);
    CHECK(info->pDynamicState->pDynamicStates[1]==VK_DYNAMIC_STATE_BLEND_CONSTANTS);
    const auto &cb=*info->pColorBlendState;
    CHECK(cb.attachmentCount==2);
    for (u32 i=0;i<2;++i) {
        const auto &a=cb.pAttachments[i];
        CHECK(a.blendEnable && a.srcColorBlendFactor==VK_BLEND_FACTOR_CONSTANT_COLOR);
        CHECK(a.dstColorBlendFactor==VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR && a.colorBlendOp==VK_BLEND_OP_ADD);
        CHECK(a.srcAlphaBlendFactor==VK_BLEND_FACTOR_ONE && a.dstAlphaBlendFactor==VK_BLEND_FACTOR_ZERO);
        CHECK(a.alphaBlendOp==VK_BLEND_OP_ADD && a.colorWriteMask==(i?7u:15u));
    }
    ++spy.built;*out=spy.plain?handle<VkPipeline>(12):blend;return VK_SUCCESS;
}
void install() {
    api.CreateGraphicsPipelines=make;
    api.DestroyPipeline=[](VkDevice,VkPipeline item,const VkAllocationCallbacks *) {if (item==blend) ++spy.destroyed;};
    api.DestroyPipelineLayout=[](VkDevice,VkPipelineLayout,const VkAllocationCallbacks *) {};
    api.DestroyShaderModule=[](VkDevice,VkShaderModule,const VkAllocationCallbacks *) {};
    api.GetPhysicalDeviceFormatProperties=[](VkPhysicalDevice,VkFormat,VkFormatProperties *p) {
        if (spy.allow) p->optimalTilingFeatures=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
    };
    api.CmdBindPipeline=[](VkCommandBuffer,VkPipelineBindPoint,VkPipeline p) {
        spy.bound=p;
        if (p==game && !spy.originalDynamic) spy.value=prior;
    };
    api.CmdSetBlendConstants=[](VkCommandBuffer,const float *v) {
        ++spy.changes;std::copy_n(v,4,spy.value.begin());
    };
    api.CmdBindDescriptorSets=[](VkCommandBuffer,VkPipelineBindPoint,VkPipelineLayout l,u32 first,
                                  u32 count,const VkDescriptorSet *s,u32,const u32 *) {
        CHECK(l==handle<VkPipelineLayout>(4) && first==2 && count==1 && *s==set);
        ++spy.sets;
    };
    api.CmdDrawIndexed=[](VkCommandBuffer,u32 count,u32 instances,u32 first,int base,u32 start) {
        CHECK(count==3 && instances==1 && !first && !base && !start);
        if (spy.bound==game) {CHECK(spy.value==prior);return;}
        if (spy.plain) CHECK(spy.bound==handle<VkPipeline>(12) && spy.sets==2);
        else CHECK(spy.bound==blend && spy.sets==spy.drawn+1);
        const Color src{1,.25f,.5f,.125f},dst{.25f,.75f,.5f,.875f};
        for (unsigned i=0;i<3;++i) spy.result[i]=src[i]*spy.value[i]+dst[i]*(1-spy.value[i]);
        spy.result[3]=src[3];
        ++spy.drawn;
    };
}

void exercise(bool dynamic,const ef::Output &packets) {
    spy={};spy.originalDynamic=dynamic;
    auto &s=rt->commands[command];
    auto &g=rt->pipelines[game];
    auto &recording=rt->recordings[command];
    g.dynamicBlend=dynamic;
    g.targets.known=true;g.targets.colors=3;
    g.targets.slots[0].native=g.targets.slots[1].native=VK_FORMAT_R8G8B8A8_UNORM;
    g.layout=std::make_shared<PipelineLayout>();
    g.layout->extras=2;g.layout->extended=handle<VkPipelineLayout>(4);
    g.layout->layout=handle<VkPipelineLayout>(8);
    g.masked.mode=ef::FragmentMode::MaskedGlow;
    g.masked.enabled[0]=true;g.masked.pipeline[0][0]=masked;
    g.recipe=std::make_shared<PipelineRecipe>();
    auto &shaders=g.recipe->sources;
    for (auto &shader:shaders) shader=std::make_shared<GraphicsShader>();
    shaders[0]->replica=handle<VkShaderModule>(5);
    shaders[1]->replica=handle<VkShaderModule>(7);
    shaders[1]->effects=true;
    shaders[1]->variants[{2,g.masked.mode,false,false}]=handle<VkShaderModule>(6);
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState colors[2]{};
    colors[0].colorWriteMask=15;colors[1].colorWriteMask=7;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    std::copy(prior.begin(),prior.end(),cb.blendConstants);
    cb.attachmentCount=2;cb.pAttachments=colors;
    VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_BLEND_CONSTANTS};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.pDynamicStates=states;dyn.dynamicStateCount=dynamic?2u:1u;
    auto &info=g.recipe->snapshot.info;
    info.pVertexInputState=&input;info.stageCount=2;info.pStages=stages;
    info.pDynamicState=&dyn;info.pColorBlendState=&cb;info.renderPass=handle<VkRenderPass>(11);
    onCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,game);
    BatchDraw base;
    base.pipeline=masked;base.extra=set;base.draw.count=3;base.instances=1;
    auto prepare=[&](BatchDraw &draw,u32 i=0) {return prepare_blend(command,s,g,packets.draws[i],draw);};
    if (dynamic) {
        CHECK(!prepare(base) && g.blends.empty());
        onCmdSetBlendConstants(command,prior.data());
        CHECK(s.blendConstants && *s.blendConstants==prior);
    }
    const auto changed=spy.changes;
    const Color expected[]={{.4375f,.625f,.5f,.125f},{.8125f,.375f,.5f,.125f}};
    for (u32 i=0;i<2;++i) {
        auto draw=base;
        CHECK(prepare(draw,i) && draw.extra==set && draw.pipeline==blend);
        record_packet(command,s,g,draw);
        CHECK(spy.result==expected[i] && spy.bound==game && spy.value==prior);
    }
    CHECK(spy.built==1 && spy.drawn==2 && spy.changes-changed==(dynamic?4u:2u));
    CHECK(!colors[0].blendEnable && !colors[1].blendEnable && info.pColorBlendState==&cb);
    CHECK(dyn.dynamicStateCount==(dynamic?2u:1u) && g.blends.size()==1);
    api.CmdDrawIndexed(command,3,1,0,0,0);
    // The same script command also works without any shader replacement.
    // Use the complete packet path and keep its pipeline distinct from the mask.
    auto plain=packets.draws.front();
    plain.glow.reset();plain.cutout={};
    const Color channels{0,.5f,1,.25f};
    plain.blendConstants=channels;
    ef::Input in{0x11223344,3};in.outputs=3;
    spy.plain=true;
    BatchDraw other;
    CHECK(prepare_packet(command,s,g,in,plain,other));
    record_packet(command,s,g,other);
    const Color mixed{.25f,.5f,.5f,.125f};
    CHECK(spy.built==2 && spy.result==mixed && spy.value==prior && g.blends.size()==2);
    spy.plain=false;
    g.blends.clear();
    CHECK(!spy.destroyed);
    recording.pins.clear();
    CHECK(spy.destroyed==1);
    spy.allow=false;
    CHECK(!prepare(base) && spy.built==2 && spy.drawn==3);
    g.blends.clear();
    spy.allow=true;
    states[0]=VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT;
    CHECK(!prepare(base) && spy.built==2 && spy.drawn==3);
    onCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,handle<VkPipeline>(15));
    CHECK(!s.blendConstants);
    rt->pipelines.clear();rt->commands.clear();rt->recordings.clear();
}
}

int main() {
    try {
        ef::Scripts scripts;
        scripts.load(fixture());
        ef::Input in{0x11223344,3};in.outputs=3;
        auto result=scripts.execute(in);
        CHECK(!result.failed && result.skip && result.draws.size()==3);
        for (auto &d:result.draws) CHECK(d.namedMaterial && d.cutout.data && d.glow);
        CHECK(result.draws[0].graphics==result.draws[1].graphics);
        const Color low{.25f,.25f,.25f,.25f},high{.75f,.75f,.75f,.75f};
        CHECK(result.draws[0].blendConstants==low && result.draws[1].blendConstants==high);
        CHECK(!result.draws[2].graphics && !result.draws[2].blendConstants);
        in.hash=0x55223344;
        auto bad=scripts.execute(in);
        CHECK(bad.failed && bad.draws.empty() && !bad.skip);
        auto runtime=std::make_unique<Runtime>();
        rt=runtime.get();rt->device=handle<VkDevice>(1);rt->physical=handle<VkPhysicalDevice>(2);
        rt->independentBlend=true;track_meshes=true;
        install();
        exercise(false,result);
        exercise(true,result);
        track_meshes=false;rt=nullptr;
        std::cout<<"blend snapshots=2 retainedMaterial=3 dynamicRestore=ok staticRestore=ok\n";
    } catch (const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
