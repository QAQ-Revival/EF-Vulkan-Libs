#include "sequence.h"
#include "replay.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
ttl::Image image(VkImageView view,bool forSampling=false) {
    auto v=rt->desc.imageViews.find(view);
    if (v==rt->desc.imageViews.end()) return {};
    const auto &info=v->second;
    auto m=rt->desc.images.find(info.image);
    if (m==rt->desc.images.end() || info.level>=m->second.mips || info.level>=32 ||
        (info.layers!=1 && !(info.layers==VK_REMAINING_ARRAY_LAYERS && m->second.layers==info.layer+1))) return {};
    const auto &base=m->second;
    if (!base.singleSample || (forSampling && !base.sampleable)) return {};
    return {base.serial,info.level,info.layer,std::max(1u,base.width>>info.level),
            std::max(1u,base.height>>info.level),info.format?info.format:base.format};
}
}

void observe_translucent(CommandState &s,const GraphicsPipeline &layout,const Packet &packet,const BatchDraw &draw) {
    if (!packet.opacity) return;
    ++rt->metrics.ttlRequests;
    if (!packet.opacity->lit) return;
    // Do not take the registry lock on every viewport change in sessions
    // with no lit translucency. A missed first value keeps the default path.
    rt->watchRaster.store(true,std::memory_order_relaxed);
    if (rt->scripts.stats().nativeTranslucency) rt->setRestoreTracking(true);
    ++rt->metrics.ttlLit;
    const auto &targets=s.dynamicTargets.known?s.dynamicTargets:layout.targets;
    if (!targets.known || !(targets.colors&1) || targets.colors&~3u || !targets.depth) return;
    auto &event=s.transparency;
    if (event.begin(rt->frame,image(attachment_view(s,targets,0)),image(attachment_view(s,targets,8),true))) {
        rt->watchDepthCopy.store(true,std::memory_order_relaxed);
        ++rt->metrics.ttlLayers;
        bool ready=false;
        if (layout.recipe && draw.maxVertex>=0 && s.passScope.covers(event.scene.width,event.scene.height)) {
            auto input=ttl::ReplayInput::from(layout.recipe->snapshot,layout,s,draw);
            ready=input && input->extent.width==event.scene.width && input->extent.height==event.scene.height;
        }
        if (ready) ++rt->metrics.ttlInputs;
        event.note(s.passScope.serial,ready);
    }
}

// The matching copy must still execute. Commit only after its pass ends.
void observe_depth_copy(VkCommandBuffer cmd,CommandState &s) {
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
    auto &event=s.transparency;
    if (!event.finish(rt->frame,image(source->image.imageView,true),image(attachment_view(s,targets,0)))) return;
    ++rt->metrics.ttlDepthCopies;
    if (!event.compatible || !event.litPass || event.litPass>=s.passScope.serial) return;
    mark_copy(cmd,s,source->image);
    const auto required=ttl::LayerPool::nominalBytes({event.scene.width,event.scene.height},event.requests);
    if (required<=ttl::layer_headroom(rt->budget.limit,rt->budget.usage)) ++rt->metrics.ttlBudgetFits;
    else ++rt->metrics.ttlBudgetLimited;
}
}
