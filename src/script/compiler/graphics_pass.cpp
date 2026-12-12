#include "compiler.h"

namespace ef::script {
bool graphics_state(SV key) {
    return key=="cull" || key=="blend" || key=="topology" || key=="depth_enable" || key=="sampler" ||
           key=="scissor_enable" || key=="blend_factor" || key=="alpha" || key=="stencil_enable" ||
           key=="depth_write_mask" || key=="depth_clip_enable" || key=="depth_func" || key=="front" ||
           key=="back" || key.starts_with("mask[") || key=="alpha_to_coverage" ||
           key.starts_with("blend_factor[") || key=="stencil_write_mask" || key=="depth_stencil_state_merge";
}

void Compiler::graphics_pass(List &list,const Section &section,const fs::path &dir) {
    auto pass=std::make_shared<GraphicsPass>();
    bool indexed=false;
    for (const auto &line:section.lines) {
        auto [key,raw]=pair_of(line);
        auto value=lower(raw);
        if (key=="drawindexed" || key=="drawindexedinstanced" || (key=="draw" && value=="from_caller")) indexed=true;
        if (key=="vs" || key=="ps") {
            auto &path=key=="vs"?list.vertex:list.pixel;
            if (value!="null") path=asset(root,dir,raw);
            if (path.empty() || value=="null") pass->unsupported=true;
        } else if (key=="hs" || key=="ds" || key=="gs") {
            if (value!="null") pass->unsupported=true;
        } else if (key=="od" || key=="o0" || key=="o1" || key.starts_with("o[")) {
            if (value=="null" && key=="o1") pass->states.emplace_back("mask[1]","0");
            else pass->redirected=true;
        } else if (graphics_state(key)) pass->states.emplace_back(key,value);
    }
    pass->vertex=list.vertex;pass->pixel=list.pixel;
    if (!pass->vertex.empty() || !pass->pixel.empty() || !pass->states.empty() || pass->unsupported || pass->redirected) {
        list.graphics=std::move(pass);
        if (indexed) ++program.stats.graphicsPasses;
    }
}
} // namespace ef::script
