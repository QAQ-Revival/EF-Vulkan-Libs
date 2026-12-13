#include "machine.h"
#include <algorithm>

namespace ef::script {
bool Machine::smooth_normal_enabled() const {
    for (const auto &[at,expected]:input->normalChecks)
        if (at<cs.params.size() && cs.params[at]==expected) return true;
    return false;
}

void Machine::capture_legacy(Packet &packet) {
    if (input->fade) packet.noFade=cs.params[input->fade->parameter]!=0;
    auto virtual_image=[&](int src) {
        if (src<0 || src>=128 || u32(src)<input->pixelViews) return View{};
        auto &v=slots.ps[src];
        return v.original<0 && v.data && v.data->image?v:View{};
    };
    if (const auto &rule=input->single) {
        const int dst=rule->role==SingleShadow::Diffuse?input->materials[0]:input->discardSlot;
        if (cs.params[rule->when] && dst>=0 && u32(dst)<input->pixelViews) {
            if (auto v=virtual_image(rule->source)) packet.slots.bind(DrawSlots::PixelViews,dst,v);
        }
        if (rule->maskSwitch>=0 && cs.params[rule->maskSwitch])
            packet.cutout=virtual_image(rule->maskSlot).record();
        return;
    }
    auto redirect=[&](int src,int dst) {
        if (src<0 || src>=128 || u32(src)<input->pixelViews || dst<0 || dst>=128 || !slots.ps[src].data) return;
        packet.slots.bind(DrawSlots::PixelViews,dst,slots.ps[src]);
    };
    if (material && cs.params[material->when]) {
        for (size_t i=0;i<input->materials.size();++i)
            redirect(material->sources[i],input->materials[i]);
        if (input->discardSlot>=0) redirect(material->discard,input->discardSlot);
        if (input->rainSlot>=0) {
            if (input->singleRainSample) packet.rainSample=virtual_image(material->rain).record();
            else redirect(material->rain,input->rainSlot);
        }
    }
    // A route with an explicit SPIR-V program already implements its
    // fragment effects. A redirected rain tap needs the combined native
    // variant, since a whole-slot substitution would change other reads.
    if (material && material->converted && (!material->explicitEffects || packet.rainSample)) {
        if (material->fade>=0) packet.noFade=cs.params[material->fade]!=0;
        if (material->effects>=0 && cs.params[material->effects]) {
            packet.cutout=virtual_image(material->cutout).record();
            auto texture=virtual_image(material->glow);
            if (texture && material->shift>=0 && input->outputs==3) {
                auto glow=std::make_shared<Glow>();
                glow->texture=texture.record();
                std::copy_n(cs.params.data()+material->shift,4,glow->shift.begin());
                packet.glow=std::move(glow);
            }
        }
        if (packet.cutout || packet.glow || packet.rainSample) return;
    }
    if (program.stats.maskRules) for (size_t i=0;i<program.patches.size();++i) {
        auto &mask=program.patches[i].mask;
        if (!mask || cs.params[mask->parameter*4+mask->lane]!=mask->value) continue;
        auto &image=slots.ps[mask->slot];
        if (!image.data || image.original>=0 || !image.data->image) continue;
        packet.maskRule=u32(i+1);
        break;
    }
    if (!program.patches.empty() && (packet.maskRule || slots.ps[60].data || slots.ps[61].data || cs.params[172*4+3]))
        packet.params=std::make_shared<std::array<float,1024>>(cs.params);
}
} // namespace ef::script
