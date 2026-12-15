#include "reserve.h"
#include <algorithm>
#include <new>

namespace ef::ttl {
bool BatchTarget::same(const BatchTarget &o) const noexcept {
    return device==o.device && pass==o.pass && framebuffer==o.framebuffer && subpass==o.subpass &&
        frame==o.frame && area.offset.x==o.area.offset.x && area.offset.y==o.area.offset.y &&
        area.extent.width==o.area.extent.width && area.extent.height==o.area.extent.height &&
        samples==o.samples && color==o.color && depth==o.depth && colorView==o.colorView &&
        depthView.view==o.depthView.view && depthView.layout==o.depthView.layout &&
        compositor==o.compositor && lifetime==o.lifetime && !lifetime.owner_before(o.lifetime) &&
        !o.lifetime.owner_before(lifetime) && enter==o.enter && leave==o.leave;
}

const Tile *PreparedBatch::tile() const noexcept {return frame->tile?&*frame->tile:nullptr;}

bool PreparedBatch::validTarget() const noexcept {
    const auto &t=target;
    if (!frame || frame->retired || frame->used || frame->frame!=t.frame || frame->revision!=revision ||
        !t.device || !t.pass || !t.framebuffer || !t.lifetime || !t.enter || !t.leave || !t.compositor ||
        !t.colorView || !t.depthView.view || t.colorView==t.depthView.view || !t.color.serial ||
        !t.depth.serial || t.color.serial==t.depth.serial || !t.color.extent(t.depth) ||
        (t.color.format!=2 && t.color.format!=10 && t.color.format!=26) ||
        (t.depth.format!=40 && t.depth.format!=41) ||
        t.samples!=VK_SAMPLE_COUNT_1_BIT || t.area.offset.x || t.area.offset.y) return false;
    const auto extent=tile()?tile()->screen():frame->size;
    return extent.width==t.area.extent.width && extent.height==t.area.extent.height &&
           extent.width==t.color.width && extent.height==t.color.height &&
           t.compositor->ready(t.device,t.pass,t.subpass,t.depthView);
}

bool PreparedBatch::validTickets(VkCommandBuffer cmd,const vk::Recording &recording) const noexcept {
    if (!commands.CmdBindDescriptorSets || !commands.CmdBindVertexBuffers || !commands.CmdBindIndexBuffer)
        return false;
    const auto extent=target.area.extent;
    const Replay *last=nullptr;
    for (auto &entry:entries) {
        const auto *r=entry.replay.get();
        if (!r || !r->current(cmd,recording) || r->frame!=frame || !r->ib.buffer || r->streams.empty() ||
            (r->indexType!=VK_INDEX_TYPE_UINT16 && r->indexType!=VK_INDEX_TYPE_UINT32) ||
            !r->pipeline || !r->pipeline->capture || !r->pipeline->layout || !r->pipeline->layout->extended ||
            r->pipeline->layout->d!=target.device || r->pipeline->layout->extras!=r->sets.size() ||
            (last && last->pinIndex>=r->pinIndex)) return false;
        const auto &input=r->pipeline->input;
        if (input.extent.width!=extent.width || input.extent.height!=extent.height ||
            input.flip!=r->draw.flipViewport ||
            !r->pipeline->capture->ready(target.device,r->draw,tile())) return false;
        for (const auto &stream:r->streams)
            if (!stream.data.buffer || stream.slot>=16 || !(overwritten&(1u<<stream.slot))) return false;
        for (const auto &set:r->sets) if (!set.set) return false;
        last=r;
    }
    return last!=nullptr;
}

VkResult PreparedBatch::prepare(Token &out,VkCommandBuffer cmd,const LiveBindings &live,
    std::span<const Ticket> tickets,const BatchTarget &target,const vk::Loader &api) noexcept {
    out.plan.reset();
    if (!cmd || tickets.empty() || tickets.size()>(UINT32_MAX-descriptorsPerDraw)/3 ||
        !api.CmdBindPipeline || !api.CreateDescriptorPool || !api.DestroyDescriptorPool)
        return VK_ERROR_INITIALIZATION_FAILED;
    auto found=live.recordings.find(cmd);
    auto state=live.commands.find(cmd);
    if (found==live.recordings.end() || state==live.commands.end() || !state->second.restore.epoch)
        return VK_ERROR_INITIALIZATION_FAILED;
    auto &recording=found->second;
    try {
        auto job=std::shared_ptr<PreparedBatch>(new PreparedBatch);
        job->target=target;
        job->commands.CmdBindPipeline=api.CmdBindPipeline;
        job->commands.CmdBindDescriptorSets=api.CmdBindDescriptorSets;
        job->commands.CmdBindVertexBuffers=api.CmdBindVertexBuffers;
        job->commands.CmdBindIndexBuffer=api.CmdBindIndexBuffer;
        job->commands.CmdSetBlendConstants=api.CmdSetBlendConstants;
        job->entries.reserve(tickets.size());
        for (const auto &ticket:tickets) {
            auto item=ticket.lock();
            if (!item || !item->current(cmd,recording)) return VK_ERROR_INITIALIZATION_FAILED;
            for (const auto &stream:item->streams) {
                if (stream.slot>=16) return VK_ERROR_FEATURE_NOT_PRESENT;
                job->overwritten|=1u<<stream.slot;
            }
            job->entries.push_back({std::move(item)});
        }
        job->frame=job->entries.front().replay->frame;
        if (!job->frame) return VK_ERROR_INITIALIZATION_FAILED;
        job->revision=job->frame->revision;
        if (!job->validTarget() || !job->validTickets(cmd,recording)) return VK_ERROR_INITIALIZATION_FAILED;
        if (!job->original.capture(cmd,live,target.device,job->overwritten)) return VK_ERROR_FEATURE_NOT_PRESENT;
        if (job->original.blend && !api.CmdSetBlendConstants) return VK_ERROR_FEATURE_NOT_PRESENT;
        // Commit both ownership records without a fallible host allocation.
        recording.pins.reserve(recording.pins.size()+1);
        recording.descriptors.reserve(recording.descriptors.size()+1);
        const auto result=job->allocate(api);
        if (result!=VK_SUCCESS) return result;
        job->poolIndex=recording.descriptors.size();
        job->pinIndex=recording.pins.size();
        recording.descriptors.push_back(job->pool);
        recording.pins.push_back(job);
        out.plan=job;
        return VK_SUCCESS;
    } catch (const std::bad_alloc &) {return VK_ERROR_OUT_OF_HOST_MEMORY;}
}

bool PreparedBatch::submit(VkCommandBuffer cmd,const LiveBindings &live,const BatchTarget &current) noexcept {
    const auto found=live.recordings.find(cmd);
    if (found==live.recordings.end()) return false;
    const auto &recording=found->second;
    if (submitted || pinIndex>=recording.pins.size() || recording.pins[pinIndex].get()!=this ||
        poolIndex>=recording.descriptors.size() || recording.descriptors[poolIndex]!=pool ||
        !original.current(cmd,live) || !target.same(current) || !validTarget() ||
        !validTickets(cmd,recording)) return false;
    submitted=true;
    for (const auto &item:entries) {
        const auto &r=*item.replay;
        r.bind(commands);
        r.pipeline->capture->emit(cmd,item.opacity,*item.step.live,r.draw,item.step.load,tile(),item.step.archive);
    }
    target.enter(cmd,target);
    target.compositor->emit(cmd,composite,target.area.extent,pairs,tile());
    target.leave(cmd,target);
    original.emit(cmd,commands);
    frame->consumed();
    return true;
}
}
