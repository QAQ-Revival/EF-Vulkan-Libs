#include "machine.h"
#include <algorithm>

namespace ef::script {
void Machine::NativeMaterial::apply_effects() {
    effects.reset();
    cutout=pendingCutout.record();
    pendingCutout={};
    if (glow.data) {
        const float mix=std::clamp(parameters[4],0.f,1.f);
        auto next=std::make_shared<Glow>();
        next->texture=glow.record();
        next->shift={parameters[0]/360.f*mix,parameters[1]/100.f*mix,
                     parameters[2]/100.f*mix,parameters[3]};
        effects=std::move(next);
    }
    glow={};
    parameters=colorDefaults;
    applied=true;
}

View &Machine::NativeMaterial::texture(SV field) {
    if (field=="glow") return glow;
    if (field=="cutout") return pendingCutout;
    if (field=="rain") return pendingRain;
    const auto index=base_index(field);
    if (index<0) throw Fault{"expected material texture"};
    return pending[index];
}

void Machine::set_material(const Instruction &i) {
    if (!input) throw Fault{"material outside a draw"};
    if (!native) native.emplace();
    switch (i.op) {
    case Op::SaveMaterial: {
        if (materialStack.size()>=128) throw Fault{"material scope depth"};
        auto &saved=materialStack.emplace_back();
        saved.activeOnly=i.a!=0;
        if (saved.activeOnly) static_cast<AppliedMaterial &>(saved.values)=*native;
        else saved.values=*native;
        break;
    }
    case Op::RestoreMaterial: {
        if (materialStack.empty() || materialStack.back().activeOnly!=bool(i.a))
            throw Fault{"unpaired material restore"};
        auto &saved=materialStack.back();
        if (saved.activeOnly) static_cast<AppliedMaterial &>(*native)=std::move(saved.values);
        else *native=std::move(saved.values);
        materialStack.pop_back();
        break;
    }
    case Op::ClearDiscard: break;
    case Op::MaterialTexture: case Op::GlowTexture: case Op::CutoutTexture: case Op::RainTexture: {
        auto texture=source({i.b,i.c});
        if (texture.data && !texture.data->image) throw Fault{"expected a 2D texture"};
        if (i.op==Op::RainTexture) native->pendingRain=std::move(texture);
        else if (i.op==Op::CutoutTexture) native->pendingCutout=std::move(texture);
        else if (i.op==Op::GlowTexture) native->glow=std::move(texture);
        else native->pending[i.a]=std::move(texture);
        break;
    }
    case Op::GlowParameter: {
        const auto value=eval(i.b);
        if (!std::isfinite(value)) throw Fault{"non-finite material parameter"};
        native->parameters[i.a]=value;
        break;
    }
    case Op::ApplyTextures:
        native->active=std::exchange(native->pending,{});
        native->rain=std::exchange(native->pendingRain,{});
        native->applied=true;
        break;
    case Op::ApplyEffects: native->apply_effects();break;
    case Op::ClearEffects:
        native->effects.reset();
        native->cutout={};
        native->applied=true;
        break;
    case Op::ClearTextures:
        native->active={};
        native->rain={};
        native->applied=true;
        break;
    case Op::ClearMaterial: native.emplace().applied=true;break;
    default: throw Fault{"invalid material command"};
    }
}

bool Machine::AppliedMaterial::bind(const Input &input,DrawSlots *slots) const {
    bool changed=cutout.data || (effects && input.outputs==3);
    if (rain.data && input.rainSlot>=0 && size_t(input.rainSlot)<input.pixelViews && input.rainSlot<128) {
        if (slots && !input.singleRainSample) slots->bind(DrawSlots::PixelViews,input.rainSlot,rain);
        changed=true;
    }
    for (size_t i=0;i<active.size();++i) {
        const auto dst=input.materials[i];
        if (!active[i].data || dst<0 || size_t(dst)>=input.pixelViews || dst>=128) continue;
        if (slots) slots->bind(DrawSlots::PixelViews,dst,active[i]);
        changed=true;
    }
    return changed;
}
} // namespace ef::script
