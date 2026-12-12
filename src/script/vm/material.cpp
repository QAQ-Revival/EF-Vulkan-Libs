#include "machine.h"
#include <algorithm>

namespace ef::script {
void Machine::NativeMaterial::apply_effects() {
    effects.reset();
    if (glow.data) {
        const float mix=std::clamp(parameters[4],0.f,1.f);
        auto next=std::make_shared<Glow>();
        next->texture=glow.record();
        next->shift={parameters[0]/360.f*mix,parameters[1]/100.f*mix,
                     parameters[2]/100.f*mix,parameters[3]};
        effects=std::move(next);
    }
    glow={};
    parameters={0,0,0,1,1};
    applied=true;
}

void Machine::set_material(const Instruction &i) {
    if (!input) throw Fault{"material outside a draw"};
    if (!native) native.emplace();
    switch (i.op) {
    case Op::MaterialTexture: case Op::GlowTexture: {
        auto texture=source({i.b,i.c});
        if (texture.data && !texture.data->image) throw Fault{"expected a 2D texture"};
        auto &target=i.op==Op::GlowTexture?native->glow:native->pending[i.a];
        target=std::move(texture);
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
        native->applied=true;
        break;
    case Op::ApplyEffects: native->apply_effects();break;
    case Op::ClearMaterial: native.emplace().applied=true;break;
    default: throw Fault{"invalid material command"};
    }
}

bool Machine::NativeMaterial::bind(const Input &input,DrawSlots *slots) const {
    bool changed=effects && input.outputs==3;
    for (size_t i=0;i<active.size();++i) {
        const auto dst=input.materials[i];
        if (!active[i].data || dst<0 || size_t(dst)>=input.pixelViews || dst>=128) continue;
        if (slots) slots->bind(DrawSlots::PixelViews,dst,active[i]);
        changed=true;
    }
    return changed;
}
} // namespace ef::script
