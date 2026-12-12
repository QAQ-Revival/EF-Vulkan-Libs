#include "sequence.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
ttl::Image image(VkImageView view) {
    auto v=rt->desc.imageViews.find(view);
    if (v==rt->desc.imageViews.end()) return {};
    const auto &info=v->second;
    auto m=rt->desc.images.find(info.image);
    if (m==rt->desc.images.end() || info.level>=m->second.mips || info.level>=32 ||
        (info.layers!=1 && !(info.layers==VK_REMAINING_ARRAY_LAYERS && m->second.layers==info.layer+1))) return {};
    const auto &base=m->second;
    if (!base.singleSample) return {};
    return {base.serial,info.level,info.layer,std::max(1u,base.width>>info.level),
            std::max(1u,base.height>>info.level),info.format?info.format:base.format};
}
}

void observe_translucent(CommandState &s,const GraphicsPipeline &layout,const Packet &packet) {
    if (!packet.opacity) return;
    ++rt->metrics.ttlRequests;
    if (!packet.opacity->lit) return;
    ++rt->metrics.ttlLit;
    const auto &targets=s.dynamicTargets.known?s.dynamicTargets:layout.targets;
    if (!targets.known || !(targets.colors&1) || targets.colors&~3u || !targets.depth) return;
    if (s.transparency.begin(rt->frame,image(attachment_view(s,targets,0)),image(attachment_view(s,targets,8)))) {
        rt->watchDepthCopy.store(true,std::memory_order_relaxed);
        ++rt->metrics.ttlLayers;
    }
}

// Retain only an interval count of same-recording matches. No extra draw,
// readback, barrier or change to the game's attachment layout is issued.
void observe_depth_copy(CommandState &s) {
    if (!s.transparency.pending(rt->frame)) return;
    auto pipeline=rt->pipelines.find(s.pipeline);
    if (pipeline==rt->pipelines.end()) return;
    const auto &p=pipeline->second;
    if (!p.ps.lodCopy || p.ps.t.size()!=1) return;
    const auto &targets=s.dynamicTargets.known?s.dynamicTargets:p.targets;
    if (!targets.known || targets.colors!=1 || targets.depth) return;
    u32 dynamic=0;
    auto source=descriptor(s,p.ps.t.front(),dynamic);
    if (!source) return;
    if (s.transparency.finish(rt->frame,image(source->image.imageView),image(attachment_view(s,targets,0))))
        ++rt->metrics.ttlDepthCopies;
}
}
