#include "machine.h"
#include <algorithm>

namespace ef::script {
// If a single, newly allocated image cannot be populated because
// its game source disappeared, keep the geometry and the original
// material. Do not commit a script's "already processed" marker.
bool Machine::omit_unavailable_texture() {
    if (!out || imageCopies.empty()) return false;
    const Data *output=nullptr;
    for (auto &v:cs.uav) if (v.data) {
        if (output && output!=v.data.get()) return false;
        output=v.data.get();
    }
    for (auto &copy:imageCopies) {
        if (copy.target.get()!=output || copy.missing || copy.source->gamePixels(nullptr)) continue;
        if (std::none_of(cs.inputs.begin(),cs.inputs.end(),[&](const auto &v){return v.data==copy.source;})) continue;
        copy.missing=true;
        out->missingTexture=true;
        ++program.stats.missingTextures;
        return true;
    }
    return false;
}

void Machine::remember_value(Id id) {
    auto &s=program.symbols[id];
    if ((!out && !menuTransaction) || s.savedValue) return;
    savedValues.push_back({id,s.alias,s.val,s.persist && changedValues.contains(id)});
    s.savedValue=true;
}

void Machine::finish_values(bool failed) {
    for (const auto &previous:savedValues) {
        auto &s=program.symbols[previous.id];
        s.savedValue=false;
        if (failed) {
            s.val=previous.value;
            s.alias=previous.alias;
            if (s.persist && !previous.dirty) changedValues.erase(previous.id);
        }
    }
    savedValues.clear();
}

void Machine::finish_draw(bool failed) {
    finish_values(failed);
    if (!savedElements.empty()) finish_ranges(failed);
    for (auto &previous:savedBindings) {
        auto &s=*previous.symbol;
        s.savedBinding=false;
        if (failed) {
            s.resource=std::move(previous.view);
            s.assigned=previous.assigned;
        }
    }
    if (failed) {
        if (paramsSaved) cs.params=savedParams;
        cs.inputs={};cs.uav={};cs.cb={};
        slots={};targets={};snapshots.clear();
        textureSlot=-1;material=nullptr;
    }
    paramsSaved=false;
    imageCopies.clear();
    native.reset();
    palette={};
    poseConfig={};
    poseSource={};
    pose={};
    poseSlot.reset();
    poseLayout=none;
    materialStack.clear();
    savedBindings.clear();
    input=nullptr;out=nullptr;
}

void Machine::capture(Packet &packet) {
    if (drawing && drawing->graphics) {
        if (drawing->graphics->redirected) throw Fault{"custom render target"};
        if (drawing->graphics->unsupported) throw Fault{"unsupported graphics stage"};
        packet.graphics=drawing->graphics;
        packet.params=std::make_shared<std::array<float,1024>>(cs.params);
        // A vertex-only override still runs the game's fragment stage.
        // Keep the same material inputs as the ordinary indexed draw.
        if (!packet.graphics->vertex_only() || !native || !native->applied) return;
    }
    if (native && native->applied) {
        native->capture(*input,packet);
        packet.noFade=native->noFade.value_or(input->fade?cs.params[input->fade->parameter]!=0:
            material && material->fadeSwitch && read(material->fadeSwitch)!=0);
        return;
    }
    if (out->nativeOnly) return;
    if (input->fade) packet.noFade=cs.params[input->fade->parameter]!=0;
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
    if (!material || !cs.params[material->when]) return;
    for (size_t i=0;i<input->materials.size();++i) {
        const int src=material->sources[i],dst=input->materials[i];
        // A real shader register takes precedence over a virtual material input.
        if (src<0 || u32(src)<input->pixelViews || dst<0 || dst>=128 || !slots.ps[src].data) continue;
        packet.slots.bind(DrawSlots::PixelViews,dst,slots.ps[src]);
    }
}
void Machine::emit(const Instruction &cmd) {
    if (cmd.op==Op::Caller && !input) return;
    if (!out || !input) throw Fault{"draw outside a render pass"};
    if (out->draws.size()>=1024) throw Fault{"draw count"};
    Draw d{};
    u32 instances=1,start=0;
    const bool nonIndexed=cmd.op==Op::Render || (cmd.op==Op::Caller && input->vertices);
    if (cmd.op==Op::Caller) {
        d=nonIndexed?Draw{input->vertices,u32(input->base),0}:Draw{input->count,input->first,input->base};
        instances=input->instances;start=input->start;
    } else if (cmd.op==Op::Render) {
        const auto &a=program.args[cmd.a];
        d={positive(eval(a[0])),positive(eval(a[cmd.b?2:1])),0};
        if (cmd.b) {instances=positive(eval(a[1]));start=positive(eval(a[3]));}
    } else if (cmd.op==Op::AutoIndexed || cmd.op==Op::AutoInstanced) {
        const auto &ib=view(program.intern("ib"));
        const auto width=ib.index_width();
        if (!width || ib.size()/width>UINT32_MAX) throw Fault{"automatic index count"};
        d.count=u32(ib.size()/width);
        if (cmd.op==Op::AutoInstanced) {instances=input->instances;start=input->start;}
    } else {
        const auto &a=program.args[cmd.a];
        const bool instanced=cmd.op==Op::Instanced;
        d={positive(eval(a[0])),positive(eval(a[instanced?2:1])),integer(eval(a[instanced?3:2]))};
        if (instanced) {instances=positive(eval(a[1]));start=positive(eval(a[4]));}
    }
    if (instances && d.count) {
        // A legacy outline can discard every fragment when a mask exists.
        // This belongs to this one emitted draw, never the whole trigger.
        if (const auto &guard=input->fade;guard && !out->nativeOnly && !drawing &&
            guard->maskSwitch>=0 && guard->maskSlot>=0 && cs.params[guard->maskSwitch]!=0 &&
            slots.ps[guard->maskSlot].original<0 && slots.ps[guard->maskSlot].data && slots.ps[guard->maskSlot].data->image) return;
        auto &packet=out->draws.emplace_back(slots,d,instances,start);
        packet.nonIndexed=nonIndexed;
        capture(packet);
        if (cmd.op==Op::Translucent && (input->outputs&1) && !(input->outputs&4)) {
            const auto &fields=program.translucency;
            auto mask=view(fields.mask);
            const float alpha=read(fields.alpha),channel=read(fields.channel);
            if (alpha>0 && std::isfinite(alpha) && std::isfinite(channel) && (alpha<1 || mask.data)) {
                packet.opacity=std::make_shared<Opacity>(Opacity{mask.record(),alpha,
                    unsigned(std::clamp(channel,0.f,3.f)),read(fields.invert)!=0,read(fields.kind)==1});
            }
        }
    }
}

static bool changed_bindings(const Slots &slots) {
    const auto changed=[](const auto &registers,DrawSlots::Stage stage) {
        for (u32 i=0;i<registers.size();++i)
            if (DrawSlots::changed(registers[i],stage,i)) return true;
        return false;
    };
    if (slots.ib.data && (slots.ib.original!=16 || slots.ib.offset)) return true;
    for (size_t i=0;i<slots.vb.size();++i) {
        const auto &v=slots.vb[i];
        if (v.data && (v.original!=int(i) || v.offset)) return true;
    }
    return changed(slots.vsCB,DrawSlots::VertexConstants) || changed(slots.psCB,DrawSlots::PixelConstants)
        || changed(slots.vs,DrawSlots::VertexViews) || changed(slots.ps,DrawSlots::PixelViews);
}

Output Machine::execute(const Input &draw) {
    Output result;
    auto it=program.triggers.find(draw.hash);
    if (it==program.triggers.end()) return result;
    // Clear the registers materialized by the last draw. Avoid building
    // temporary arrays of empty views for every unused shader slot.
    auto unbind=[](auto &range) {
        for (auto &v:range) if (v.data || v.original!=-1) v={};
    };
    slots.ib={};slots.wideBlend=false;
    unbind(slots.vb);unbind(slots.vsCB);unbind(slots.psCB);
    unbind(slots.vs);unbind(slots.ps);unbind(targets);
    snapshots.clear();
    unbind(cs.inputs);unbind(cs.uav);unbind(cs.cb);
    // A mapped buffer can change between two calls even in one frame.
    instance.source.reset();
    input=&draw;
    auto enabled=program.names.find("$\\efmiv1\\enable_mods");
    if (enabled!=program.names.end() && !program.symbols[enabled->second].val) { input=nullptr; return result; }
    textureSlot=-1;
    out=&result;
    struct DrawScope {
        Machine &vm;
        size_t events=vm.presetEvents.size();
        bool failed=true;
        ~DrawScope(){
            if (failed) vm.presetEvents.resize(events);
            vm.finish_draw(failed);
        }
    } scope{*this};
    budget=500000;
    if (draw.number) serial=draw.number; else ++serial;
    try {
        material=nullptr;
        // The same shader can serve native and legacy characters. Keep the
        // legacy material callbacks only for draws with a legacy participant.
        result.nativeOnly=program.stats.nativeEntries && std::none_of(it->second.begin(),it->second.end(),
            [&](const Trigger &t){return !t.native && t.accepts(draw.arguments());});
        for (auto hook:draw.shaderCommands) if (hook.before) run(hook.before);
        for (const auto &rule:program.materials) if (draw.pixelFilter==rule.filter) {
            material=&rule;
            if (!result.nativeOnly) run(rule.before);
            break;
        }
        for (const auto &t:it->second) {
            if (!t.accepts(draw.arguments())) continue;
            result.matched=true;
            ++program.stats.matches;
            run(t.command);
        }
        if (result.matched && result.draws.empty() && !result.skip) {
            // Height and material helpers may replace a binding and rely on
            // the caller's original draw. Capture it before post restores.
            if (changed_bindings(slots) || (native && native->bind(draw,nullptr))) {
                emit({Op::Caller});
                result.skip=true;
            }
        }
        for (const auto &t:it->second) if (t.post && t.accepts(draw.arguments())) run(t.post);
        if (material && !result.nativeOnly) run(material->after);
        for (auto hook:draw.shaderCommands) if (hook.after) run(hook.after);
        if (!materialStack.empty()) throw Fault{"unpaired material save"};
    } catch (const KeepOriginal &) {
        result.poses.reset();
        // Keep the identity observations across frames. Roll back all
        // ordinary script changes and discard the entire partial batch.
        result.draws.clear();
        result.skip=false;
        return result;
    } catch (const Fault &e) {
        result.poses.reset();
        record_fault(e.what);
        result.draws.clear();
        result.skip=false;
    }
    scope.failed=result.failed || result.missingTexture;
    if (!scope.failed && result.matched) hiddenUidThisFrame|=draw.uidControlled&draw.uidHidden;
    return result;
}
} // namespace ef::script
