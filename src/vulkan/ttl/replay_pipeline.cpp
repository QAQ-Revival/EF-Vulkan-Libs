#include "replay.h"
#include "shader/fragment.h"
#include "shader/camera_fade.h"
#include "shader/rain.h"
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

struct Effect {
    std::optional<FragmentMode> mode;
    bool rain{},noFade{};
};

// Match the effective pipeline, including the two independent variant axes.
// Neither the presence of a texture nor an original request proves selection.
std::optional<Effect> selected(const vk::GraphicsPipeline &g,const vk::BatchDraw &b) {
    if (!b.extra && !b.noFade) {
        if (b.wide?g.wide && b.pipeline==g.wide:!b.pipeline) return Effect{};
        return {};
    }
    if (!b.pipeline || b.pipeline==g.script.get(b.wide,false)) return {};
    std::optional<Effect> result;
    auto match=[&](FragmentMode mode,bool rain,VkPipeline pipeline) {
        if (b.noFade) {
            auto it=g.noFade.find({mode,b.wide,rain});
            pipeline=it==g.noFade.end()?VK_NULL_HANDLE:it->second;
        }
        if (pipeline!=b.pipeline) return true;
        if (result) return false;
        result=Effect{mode,rain,b.noFade};
        return true;
    };
    if (!b.extra) {
        if (!match(FragmentMode::NoFade,false,VK_NULL_HANDLE)) return {};
    } else for (auto variant:{&g.masked,&g.glow,&g.rain}) {
        for (bool rain:{false,true}) {
            if (!variant->enabled[rain] || (!rain && variant->mode==FragmentMode::Rain)) continue;
            if (!match(variant->mode,rain,variant->get(b.wide,rain))) return {};
        }
    }
    return result;
}

std::vector<u32> rebuild(const vk::GraphicsPipeline &g,const Effect &fx,std::string &error) {
    auto &ps=*g.pixelSource;
    std::span<const u32> original=ps.original;
    std::optional<RainSample> tap;
    if (fx.rain) {
        if (!ps.rain || !g.ps.singleRainSample) return {};
        tap=rain_sample(original,g.ps);
        if (!tap || tap->texture!=g.ps.rainSlot || tap->texture!=ps.rain->texture ||
            tap->loadWord!=ps.rain->loadWord || tap->variable!=ps.rain->variable) return {};
    }
    Patched edited;
    if (fx.noFade) {
        auto at=camera_fade_operand(original);
        if (!at || !ps.fadeOperand || at!=*ps.fadeOperand || at+1>=original.size()) return {};
        edited={ps.original,1};
        edited.words[at]=edited.words[at+1]; // Do not renumber IDs or move the proven rain load.
        if (fx.mode==FragmentMode::NoFade) return validate_fragment(original,std::move(edited),error).words;
        original=edited.words;
    }
    if (!fx.mode) return ps.original;
    if (*fx.mode==FragmentMode::Script || *fx.mode==FragmentMode::NoFade) return {};
    return material_fragment(original,g.layout->extras,*fx.mode,error,tap?&*tap:nullptr).words;
}
}

bool ReplayPipeline::matches(const vk::GraphicsPipeline &g,const vk::CommandState &s,const vk::BatchDraw &b) const {
    if (!layout || layout!=g.layout || !layout->extended || !layout->extras || layout->extras>s.sets.size() ||
        !source || g.recipe!=source || !s.pipeline || original!=s.pipeline ||
        effective!=(b.pipeline?b.pipeline:s.pipeline)) return false;
    const auto effect=selected(g,b);
    return effect && effect->mode==mode && effect->rain==rain && effect->noFade==noFade;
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
    auto fx=selected(g,b);
    if (!fx) return {};
    p->mode=fx->mode;p->rain=fx->rain;p->noFade=fx->noFade;
    if (!p->matches(g,s,b)) return {};
    p->input=std::move(*input);
    std::string error;
    const auto lit=rebuild(g,*fx,error);
    if (lit.empty()) return {};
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
