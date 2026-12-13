#include "replay.h"
#include "shader/patch.h"
#include <spirv/unified1/spirv.h>

namespace ef::ttl {
namespace {
// Snapshot capture strips module handles. Reject cases requiring unseen
// push bytes or specialization instead of reconstructing them from defaults.
bool independent(std::span<const u32> words) {
    if (words.size()<6 || words[0]!=SpvMagicNumber) return false;
    for (size_t at=5;at<words.size();) {
        const auto n=words[at]>>16,op=words[at]&65535;
        if (!n || n>words.size()-at || (op>=SpvOpSpecConstantTrue && op<=SpvOpSpecConstantOp) ||
            (op==SpvOpVariable && (n<4 || words[at+3]==SpvStorageClassPushConstant))) return false;
        at+=n;
    }
    return true;
}
}

bool ReplayPipeline::matches(const vk::GraphicsPipeline &g,const vk::CommandState &s,const vk::BatchDraw &b) const {
    if (!layout || layout!=g.layout || !layout->extended || !layout->extras || layout->extras>s.sets.size() ||
        !source || g.recipe!=source || !s.pipeline || original!=s.pipeline || b.noFade ||
        effective!=(b.pipeline?b.pipeline:s.pipeline)) return false;
    if (!mode) return !b.extra && (b.wide?(g.wide && b.pipeline==g.wide):!b.pipeline);
    if (!b.extra || !b.pipeline) return false;
    const auto &variant=*mode==FragmentMode::Glow?g.glow:g.masked;
    return (*mode==FragmentMode::Glow || *mode==FragmentMode::Cutout || *mode==FragmentMode::MaskedGlow) &&
           variant.mode==*mode && variant.get(b.wide,false)==b.pipeline;
}

std::shared_ptr<const ReplayPipeline> ReplayPipeline::build(const vk::GraphicsPipeline &g,
    const vk::CommandState &s,const vk::BatchDraw &b,const Layer &layer,const MaskCode &mask,
    VkDescriptorSetLayout extraLayout,Pin owner,const vk::Loader &api) {
    if (!g.recipe || !g.layout || !owner || !extraLayout || !api.CreateShaderModule ||
        !api.DestroyShaderModule || mask.set!=g.layout->extras) return {};
    const auto &snapshot=g.recipe->snapshot;
    auto input=ReplayInput::from(snapshot,g,s,b);
    if (!input) return {};
    const unsigned vertex=snapshot.info.pStages[0].stage==VK_SHADER_STAGE_VERTEX_BIT?0:1;
    const auto &vs=g.recipe->sources[vertex],&ps=g.recipe->sources[1-vertex];
    if (!vs || !ps || !vs->replayable || !ps->replayable || ps!=g.pixelSource ||
        vs->device!=g.layout->d || ps->device!=g.layout->d || (b.extra && !ps->effects) ||
        !independent(vs->original) || !independent(ps->original)) return {};
    auto p=std::shared_ptr<ReplayPipeline>(new ReplayPipeline);
    p->original=s.pipeline;p->effective=b.pipeline?b.pipeline:s.pipeline;
    p->source=g.recipe;p->layout=g.layout;p->extraLayoutOwner=std::move(owner);
    if (b.extra) p->mode=b.pipeline==g.glow.get(b.wide,false)?FragmentMode::Glow:g.masked.mode;
    if (!p->matches(g,s,b)) return {};
    p->input=std::move(*input);
    std::string error;
    std::span<const u32> lit=ps->original;
    Patched native;
    if (p->mode) {
        native=material_fragment(lit,mask.set,*p->mode,error);
        if (!native.matched || native.words.empty()) return {};
        lit=native.words;
    }
    p->capture=std::make_shared<Capture>();
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.pCode=vs->original.data();module.codeSize=vs->original.size()*sizeof(u32);
    VkShaderModule shader{};
    if (api.CreateShaderModule(g.layout->d,&module,nullptr,&shader)!=VK_SUCCESS) return {};
    CaptureRecipe recipe;
    recipe.vertex={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,shader,"main"};
    recipe.input=p->input.view();recipe.front=p->input.front;
    recipe.layout=g.layout->extended;recipe.extras=extraLayout;
    const auto rc=p->capture->createTiled(layer,recipe,mask,lit);
    api.DestroyShaderModule(g.layout->d,shader,nullptr);
    if (rc!=VK_SUCCESS) return {};
    return p;
}
}
