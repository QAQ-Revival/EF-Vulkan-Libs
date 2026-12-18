#include "machine.h"
#include <algorithm>

namespace ef::script {
void Machine::NativeMaterial::apply_effects() {
    effects.reset();
    cutout=std::exchange(pendingCutout,{});
    emission=std::exchange(glow,{});
    const float mix=std::clamp(parameters[4],0.f,1.f);
    controls[HueTurns]=parameters[0]/360.f*mix;
    controls[SaturationOffset]=parameters[1]/100.f*mix;
    controls[ValueOffset]=parameters[2]/100.f*mix;
    controls[Intensity]=parameters[3];
    controls[EffectsEnabled]=1;
    parameters=colorDefaults;
    applied=true;
}

View &Machine::NativeMaterial::texture(SV field) {
    const bool bound=field.starts_with(activePrefix);
    if (bound) field.remove_prefix(activePrefix.size());
    if (field=="glow") return bound?emission:glow;
    if (field=="cutout") return bound?cutout:pendingCutout;
    if (field=="rain") return bound?rain:pendingRain;
    if (field=="discard") return bound?discard:pendingDiscard;
    const auto index=base_index(field);
    if (index<0) throw Fault{"expected material texture"};
    return bound?active[index]:pending[index];
}

void Machine::set_material(const Instruction &i) {
    if (!input) throw Fault{"material outside a draw"};
    if (!native) native.emplace();
    switch (i.op) {
    case Op::NoFade: {
        const auto value=eval(i.a);
        if (!std::isfinite(value)) throw Fault{"non-finite fade control"};
        native->noFade=value!=0;
        native->applied=true;
        break;
    }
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
    case Op::DiscardTexture:
    case Op::ActiveTexture: case Op::MaterialTexture: case Op::GlowTexture: case Op::CutoutTexture: case Op::RainTexture: {
        auto texture=source({i.b,i.c});
        if (texture.data && !texture.data->image) throw Fault{"expected a 2D texture"};
        if (i.op==Op::ActiveTexture) {
            native->texture(program.symbols[i.a].name)=std::move(texture);
            native->applied=true;
        } else if (i.op==Op::DiscardTexture) native->pendingDiscard=std::move(texture);
        else if (i.op==Op::RainTexture) native->pendingRain=std::move(texture);
        else if (i.op==Op::CutoutTexture) native->pendingCutout=std::move(texture);
        else if (i.op==Op::GlowTexture) native->glow=std::move(texture);
        else native->pending[i.a]=std::move(texture);
        break;
    }
    case Op::ActiveParameter: case Op::GlowParameter: {
        const auto value=eval(i.b);
        if (!std::isfinite(value)) throw Fault{"non-finite material parameter"};
        if (i.op==Op::ActiveParameter) {
            native->controls[i.a]=value;
            native->applied=true;
        } else native->parameters[i.a]=value;
        break;
    }
    case Op::ApplyTextures:
        native->active=std::exchange(native->pending,{});
        native->rain=std::exchange(native->pendingRain,{});
        native->discard=std::exchange(native->pendingDiscard,{});
        native->controls[TexturesEnabled]=1;
        native->applied=true;
        break;
    case Op::ApplyEffects: native->apply_effects();break;
    case Op::ClearEffects:
        native->effects.reset();
        native->emission={};
        native->cutout={};
        std::fill_n(native->controls.begin(),EffectsEnabled+1,0.f);
        native->applied=true;
        break;
    case Op::ClearTextures:
        native->active={};
        native->rain={};
        native->discard={};
        native->controls[TexturesEnabled]=0;
        native->applied=true;
        break;
    case Op::ClearMaterial: native.emplace().applied=true;break;
    default: throw Fault{"invalid material command"};
    }
}

bool Machine::AppliedMaterial::bind(const Input &input,DrawSlots *slots,const NativeOptions &options) const {
    const bool canEmit=options.glow && emission.data && input.outputs==3 && input.allowImplicitGlow;
    bool changed=noFade.value_or(false) || (controls[EffectsEnabled] && (cutout.data || canEmit));
    if (!controls[TexturesEnabled]) return changed;
    if (discard.data && input.discardSlot>=0 && u32(input.discardSlot)<input.pixelViews && input.discardSlot<128) {
        if (slots) slots->bind(DrawSlots::PixelViews,input.discardSlot,discard);
        changed=true;
    }
    if (options.rain && rain.data && input.rainSlot>=0 && size_t(input.rainSlot)<input.pixelViews && input.rainSlot<128) {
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

void Machine::AppliedMaterial::capture(const Input &input,Packet &packet,const NativeOptions &options) {
    packet.namedMaterial=true;
    bind(input,&packet.slots,options);
    if (options.rain && controls[TexturesEnabled] && input.singleRainSample && input.rainSlot>=0 &&
        u32(input.rainSlot)<input.pixelViews) packet.rainSample=rain.record();
    if (!controls[EffectsEnabled]) return;
    packet.cutout=cutout.record();
    if (!options.glow || input.outputs!=3 || !emission.data) return;
    if (input.auxiliaryGlow && !packet.graphics && !packet.params && !packet.cutout.data && !packet.rainSample.data) {
        // Keep this mesh, its bindings and the applied material state. Only
        // the emission snapshot is unnecessary on this auxiliary pass.
        packet.auxiliaryGlow=true;
        return;
    }
    const auto texture=emission.record();
    const std::array<float,4> shift{controls[HueTurns],controls[SaturationOffset],controls[ValueOffset],controls[Intensity]};
    if (!effects || effects->texture!=texture || effects->shift!=shift)
        effects=std::make_shared<Glow>(texture,shift);
    packet.glow=effects;
}
} // namespace ef::script
