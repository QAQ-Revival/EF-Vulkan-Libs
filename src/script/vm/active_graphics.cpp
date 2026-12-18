#include "machine.h"
#include "script/attachment_state.h"

namespace ef::script {
namespace {
bool same_attachment(const View &saved,const View &live,u32 slot) {
    if (!saved.data || !live.data || !saved.data->image || !live.data->image ||
        saved.original!=400+int(slot) || live.original!=saved.original ||
        saved.offset || saved.length || !saved.data->imageViewSerial ||
        saved.data->imageViewSerial!=live.data->imageViewSerial) return false;
    if (saved.viewFormat && live.data->format!="dxgi"+std::to_string(saved.viewFormat)) return false;
    return saved.data->width && saved.data->height && saved.data->width==live.data->width &&
        saved.data->height==live.data->height && saved.data->format==live.data->format;
}

bool reads_attachment(const DrawSlots &slots,const View &attachment) {
    for (const auto &b:slots.bindings) {
        const auto &v=b.view;
        if (!v.data || !v.data->image) continue;
        if (v.data==attachment.data || v.data->imageViewSerial==attachment.data->imageViewSerial ||
            ((v.data->identity&0x20000000u) && v.data->identity==attachment.data->identity)) return true;
    }
    return false;
}
}

// A saved reference to exactly the same view can stay in the current
// render pass. A resource copy, different mip or recycled handle cannot.
std::shared_ptr<const GraphicsPass> Machine::active_graphics(const GraphicsPass &pass,const DrawSlots &bindings) {
    const auto &binding=pass.target;
    if (!input || !input->resolve || !input->knownTargets || binding.route!=TargetRoute::Resource ||
        !(binding.references&1) || (binding.viewport && !input->fullTargetViewport)) throw KeepOriginal{};
    const u32 active=input->outputs|(input->depth?1u<<8:0);
    if (binding.references&~active) throw KeepOriginal{};
    u32 disabled=0;
    for (u32 i=0;i<targets.size();++i) {
        const auto &v=targets[i];
        const u32 bit=1u<<i;
        if (!(active&bit)) {
            if (v) throw KeepOriginal{};
            continue;
        }
        // A masked attachment remains physically present in the subpass.
        // Aliases through a different descriptor view are also unsafe.
        const auto live=input->resolve(i==8?"od":"o"+std::to_string(i));
        if (!live.data || !live.data->imageViewSerial || reads_attachment(bindings,live)) throw KeepOriginal{};
        if (!v) {
            if (binding.references&bit) throw KeepOriginal{};
            if ((binding.unbound&bit) && v.original!=-2) throw KeepOriginal{};
            if (v.original==-2) disabled|=bit;
            continue;
        }
        if ((binding.unbound&bit) || !same_attachment(v,live,i)) throw KeepOriginal{};
    }
    if (!disabled && pass.states.empty() && pass.vertex.empty() && pass.pixel.empty()) return {};
    const auto key=std::pair{&pass,disabled};
    if (auto found=rebound.find(key);found!=rebound.end()) return found->second;
    auto graphics=std::make_shared<GraphicsPass>(pass);
    graphics->target={};
    graphics->redirected=false;
    disable_outputs(*graphics,disabled);
    rebound.emplace(key,graphics);
    return graphics;
}
} // namespace ef::script
