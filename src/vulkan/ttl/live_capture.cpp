#include "live_device.h"
#include "vulkan/runtime_state.h"
#include "vulkan/resources/textures.h"
#include <algorithm>

namespace ef::vk {
ReplayScope::ReplayScope(VkCommandBuffer cmd,const CommandState &s,const Input &in,const Output &out) noexcept {
    if (!s.restore.epoch || !in.depth || !in.outputs || !out.skip || in.vertices || !api.CmdDrawIndexedIndirect ||
        !rt->scripts.stats().nativeTranslucency || !s.passScope.covers(in.targetWidth,in.targetHeight) ||
        std::none_of(out.draws.begin(),out.draws.end(),[](const auto &p){return p.opacity && p.opacity->lit;})) return;
    try {
        auto &record=rt->recordings[cmd];
        if (record.replay || (record.pending && record.pending->rejected)) return;
        auto r=std::make_shared<ttl::ReplayResources>();
        r->cmd=cmd;
        r->screen={u32(in.targetWidth),u32(in.targetHeight)};
        r->uniformAlignment=rt->uniformRefAlignment;
        r->storageAlignment=rt->storageRefAlignment;
        record.replay=std::move(r);
        recording=&record;
    } catch (...) { /* Keep the ordinary packet path. */ }
}

ReplayScope::~ReplayScope() {
    if (!recording) return;
    if (!completed && recording->pending) recording->pending->reject();
    recording->replay.reset();
}

namespace {
bool begin(ttl::Pending &p,VkCommandBuffer cmd,const CommandState &s,const GraphicsPipeline &g) {
    const auto &event=s.transparency;
    if (!s.restore.epoch || !event.compatible || !event.pending(rt->frame) || event.litPass!=s.passScope.serial ||
        !s.passScope.covers(event.scene.width,event.scene.height)) return false;
    const auto &targets=s.dynamicTargets.known?s.dynamicTargets:g.targets;
    const auto colour=attachment_view(s,targets,0),depth=attachment_view(s,targets,8);
    if (p.cmd) return p.epoch==s.restore.epoch && p.frame==rt->frame && !p.litEnded &&
        p.litPass==event.litPass && p.colourView==colour && p.depthView==depth;
    const auto c=rt->desc.imageViews.find(colour),z=rt->desc.imageViews.find(depth);
    if (c==rt->desc.imageViews.end() || z==rt->desc.imageViews.end() || !c->second.serial || !z->second.serial ||
        c->second.image==z->second.image || c->second.format!=26 || z->second.format!=40) return false;
    p.cmd=cmd;p.epoch=s.restore.epoch;p.frame=rt->frame;p.litPass=event.litPass;
    p.colour=event.scene;p.depth=event.depth;
    p.colourView=colour;p.depthView=depth;
    p.colourImage=c->second.image;p.depthImage=z->second.image;
    p.colourStamp=c->second.serial;p.depthStamp=z->second.serial;
    p.colourLayout=s.passScope.stored.colour;p.depthLayout=s.passScope.stored.depth;
    if (!rt->transparency) rt->transparency=std::make_shared<ttl::LiveDevice>(rt->device,api.device,rt->memory);
    return rt->transparency->begin(p,rt->budget);
}

bool parameters(const Packet &p,const BatchDraw &draw,ttl::ReplayResources &r,ttl::CaptureDraw &opacity) {
    const auto &data=*p.opacity;
    auto sample=[&](const View &v,ttl::Sample &output) {
        auto image=rt->kernels.image(v.data?v:rt->opaque);
        if (!image || !image->compatible()) return false;
        auto view=image->sampled(v.viewFormat);
        if (!view) return false;
        output={view,VK_IMAGE_LAYOUT_GENERAL};
        r.images.try_emplace(view,std::move(image));
        return true;
    };
    if (p.cutout.data) {
        // Repeat exactly the image view that was bound for the lit shader.
        auto set=r.sets.find(draw.extra);
        if (set==r.sets.end()) return false;
        auto binding=set->second.bindings.find(2);
        if (binding==set->second.bindings.end() || !binding->second.image.view) return false;
        opacity.cutout=binding->second.image;
    } else if (!sample({},opacity.cutout)) return false;
    if (data.mask.data) {
        if (!sample(data.mask,opacity.mask)) return false;
    } else opacity.mask=opacity.cutout; // Binding must be valid even with the mask flag off.
    ttl::MaskParams params{data.alpha,data.channel,data.invert?1u:0u,
        (data.mask.data?ttl::MaskParams::masked:0u)|(p.cutout.data?ttl::MaskParams::cutout:0u)};
    auto buffer=stream(r.cmd,{reinterpret_cast<const unsigned char *>(&params),sizeof(params)});
    if (!buffer.buffer) return false;
    opacity.params={buffer.buffer,buffer.offset,sizeof(params)};
    r.opacity.emplace(std::pair{buffer.buffer,buffer.offset},params);
    return true;
}
}

void queue_layer(VkCommandBuffer cmd,CommandState &s,const GraphicsPipeline &g,const Packet &p,
                 BatchDraw &draw) noexcept {
    if (!p.opacity || !p.opacity->lit) return;
    auto found=rt->recordings.find(cmd);
    if (found==rt->recordings.end()) return;
    auto &record=found->second;
    if (!record.replay) {
        if (record.pending) record.pending->reject();
        return;
    }
    try {
        if (!record.pending) record.pending=std::make_shared<ttl::Pending>();
        auto &job=*record.pending;
        if (job.rejected) return;
        job.reject(); // Reinstate eligibility only after a complete freeze.
        if (draw.indirect.buffer || draw.start || draw.blendConstants || p.graphics || !g.recipe ||
            !begin(job,cmd,s,g)) {++rt->metrics.ttlIneligible;return;}
        auto pipeline=rt->transparency->pipeline(g,s,draw,*job.layers->compatible());
        if (!pipeline) {++rt->metrics.ttlPipelineMiss;return;}
        ttl::CaptureDraw opacity{};
        if (!parameters(p,draw,*record.replay,opacity)) {++rt->metrics.ttlResourceMiss;return;}
        ttl::ReplayOwners owners{rt->replaySamplers,rt->desc,api,&job};
        auto ticket=ttl::Replay::freeze(record,g,s,draw,pipeline,*record.replay,job.layers,opacity,&owners);
        if (ticket.expired()) {++rt->metrics.ttlResourceMiss;return;}
        job.rejected=false;
        if (!job.arm(draw,ticket)) {job.reject();++rt->metrics.ttlIneligible;return;}
        ++rt->metrics.ttlArmed;
    } catch (...) {
        if (record.pending) record.pending->reject();
        ++rt->metrics.ttlResourceMiss;
    }
}
} // namespace ef::vk
