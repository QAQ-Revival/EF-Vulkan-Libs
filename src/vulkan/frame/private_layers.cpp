#include "private_layers.h"
#include "script/syntax.h"
#include "vulkan/resources/images.h"
#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace ef::vk {
namespace {
bool same(const OverlayItem &a,const OverlayItem &b) {
    return a.target==b.target && a.style==b.style && a.count==b.count && a.start==b.start &&
        a.instances==b.instances && a.firstInstance==b.firstInstance && a.image==b.image &&
        a.textures==b.textures && (!a.count || !memcmp(a.params.data(),b.params.data(),sizeof(a.params)));
}
}

bool same_layers(std::span<const OverlayItem> a,std::span<const OverlayItem> b) {
    return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),same);
}

// A draw can produce a sequence of private colour images before any
// game output. Require a clear before the first writer and a consumer
// in the same script invocation. No scene, depth or mapped input escapes.
bool private_layers(std::span<const TargetCommand> commands,const Output &ordinary,
                    std::vector<OverlayItem> &items) {
    if (commands.empty() || commands.size()>64 || ordinary.draws.empty()) return false;
    std::unordered_set<const Data *> cleared,written;
    items.reserve(commands.size());
    for (const auto &command:commands) {
        const auto &color=command.color;
        const auto &p=command.packet;
        if (command.beforeDraw || command.depth || !color.data || !color.data->privateColor ||
            color.original>=0 || color.data->texture || color.data->bytes ||
            !color.data->file.empty() || color.data->imageViewSerial || color.data->gamePixels) return false;
        const auto fmt=script::format_code(color.data->format);
        if (!fmt || (color.viewFormat && color.viewFormat!=fmt)) return false;
        auto &item=items.emplace_back();
        item.target=color;
        item.target.viewFormat=fmt;
        if (!p) {
            cleared.insert(color.data.get());
            written.erase(color.data.get());
            if (cleared.size()>8) return false;
            continue;
        }
        if (!cleared.contains(color.data.get()) || !p->nonIndexed || !p->params || !p->instances ||
            !p->draw.count || p->draw.count>65536 || p->draw.count-1>UINT32_MAX-p->draw.first ||
            p->instances-1>UINT32_MAX-p->start || !p->graphics || p->graphics->unsupported ||
            !p->graphics->target.viewport || p->graphics->target.references!=1 ||
            p->graphics->vertex.empty() || p->graphics->pixel.empty()) return false;
        item.vertex=p->graphics->vertex;item.pixel=p->graphics->pixel;
        item.style=p->graphics;item.params=*p->params;
        item.count=p->draw.count;item.start=p->draw.first;
        item.instances=p->instances;item.firstInstance=p->start;
        for (const auto &binding:p->slots.bindings) {
            if (binding.stage!=DrawSlots::VertexViews && binding.stage!=DrawSlots::PixelViews) continue;
            auto &v=binding.view;
            // Keep a missing marker for unsupported slots. An inactive
            // register must not cause rejection or retain game memory.
            View input;
            if (v.data && v.data->image && !v.data->mapped && !v.data->gamePixels && !v.data->imageViewSerial &&
                v.original<0 && (cleared.contains(v.data.get()) || !v.data->file.empty())) input=v;
            if (binding.slot==100 && binding.stage==DrawSlots::PixelViews) item.image=std::move(input);
            else item.textures.push_back({DrawSlots::source_slot(binding.stage,binding.slot),std::move(input)});
        }
        written.insert(color.data.get());
    }
    bool consumed=false;
    auto allowed=[&](const View &v) {
        if (!v.data || !cleared.contains(v.data.get())) return true;
        if (!written.contains(v.data.get()) ||
            (v.viewFormat && v.viewFormat!=script::format_code(v.data->format))) return false;
        consumed=true;
        return true;
    };
    for (const auto &packet:ordinary.draws) {
        for (const auto &b:packet.slots.bindings) if (!allowed(b.view)) return false;
        if (!allowed(packet.cutout) || !allowed(packet.rainSample) ||
            (packet.glow && !allowed(packet.glow->texture)) ||
            (packet.opacity && !allowed(packet.opacity->mask))) return false;
    }
    return consumed;
}
} // namespace ef::vk
