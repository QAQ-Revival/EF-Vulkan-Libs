#include "compiler.h"
#include "target.h"
#include <sstream>

namespace ef::script {
bool graphics_state(SV key) {
    return key=="cull" || key=="blend" || key=="topology" || key=="depth_enable" || key=="sampler" ||
           key=="scissor_enable" || key=="blend_factor" || key=="alpha" || key=="stencil_enable" ||
           key=="depth_write_mask" || key=="depth_clip_enable" || key=="depth_func" || key=="front" ||
           key=="back" || key.starts_with("mask[") || key=="alpha_to_coverage" ||
           key.starts_with("blend_factor[") || key=="stencil_write_mask" || key=="depth_stencil_state_merge";
}

namespace {
// A fixed-function override leaves the original shader pair in place.
// Require all four explicit values and no other state or output edits.
bool constant_blend(const GraphicsPass &pass,std::array<SV,4> &values) {
    if (pass.unsupported || pass.redirected || !pass.vertex.empty() || !pass.pixel.empty() ||
        pass.states.size()!=5) return false;
    bool equation=false;
    for (const auto &[key,value]:pass.states) {
        if (key=="blend") {
            std::istringstream in(value);
            string op,src,dst,extra;
            if (equation || !(in>>op>>src>>dst) || (in>>extra) || op!="add" ||
                src!="blend_factor" || dst!="inv_blend_factor") return false;
            equation=true;
            continue;
        }
        if (!key.starts_with("blend_factor[") || key.size()!=15 || key[14]!=']' ||
            key[13]<'0' || key[13]>'3' || value.empty()) return false;
        auto &slot=values[key[13]-'0'];
        if (!slot.empty()) return false;
        slot=value;
    }
    return equation;
}
}

void Compiler::graphics_pass(List &list,const Section &section,const fs::path &dir) {
    auto pass=std::make_shared<GraphicsPass>();
    bool draws=false,unknown=false;
    for (const auto &line:section.lines) {
        auto [key,raw]=pair_of(line);
        auto value=lower(raw);
        if (key=="drawindexed" || key=="drawindexedinstanced" || key=="draw" || key=="drawinstanced") draws=true;
        if (key=="vs" || key=="ps") {
            auto &path=key=="vs"?list.vertex:list.pixel;
            if (value!="null") path=asset(root,dir,raw);
            if (path.empty() || value=="null") pass->unsupported=true;
        } else if (key=="hs" || key=="ds" || key=="gs") {
            if (value!="null") pass->unsupported=true;
        } else if (key=="o1" && value=="null") {
            pass->states.emplace_back("mask[1]","0");
            pass->target.secondaryMask=true;
        } else if (key=="od" || key=="o0" || key=="o1" || key.starts_with("o[")) {
            pass->redirected=true;
            auto parsed=target_operand(value);
            if (key=="o0" && pass->target.route==TargetRoute::Inherit) {
                parsed.depth=pass->target.depth;
                parsed.secondaryMask=pass->target.secondaryMask;
                pass->target=parsed;
            } else if (key=="od" && !pass->target.depth && parsed.route==TargetRoute::Resource &&
                       !parsed.viewport && !parsed.uncached) pass->target.depth=true;
            else unknown=true;
        } else if (graphics_state(key)) pass->states.emplace_back(key,value);
    }
    pass->vertex=list.vertex;pass->pixel=list.pixel;
    if (pass->redirected && (unknown || pass->target.secondaryMask ||
        (pass->target.depth && pass->target.route!=TargetRoute::Resource)))
        pass->target.route=TargetRoute::Unsupported;
    std::array<SV,4> values{};
    if (constant_blend(*pass,values)) {
        try {
            std::array<Id,4> ids{};
            for (unsigned i=0;i<ids.size();++i) ids[i]=expression(values[i]);
            pass->blendExpressions=ids;
        } catch (const Fault &) {pass->unsupported=true;}
    }
    if (!pass->vertex.empty() || !pass->pixel.empty() || !pass->states.empty() || pass->unsupported || pass->redirected) {
        list.graphics=std::move(pass);
        if (draws) ++program.stats.graphicsPasses;
    }
}
} // namespace ef::script
