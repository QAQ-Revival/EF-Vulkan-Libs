#include "pending.h"
#include <cstring>

namespace ef::ttl {
namespace {
using Args=VkDrawIndexedIndirectCommand;
unsigned char *instance_count(const vk::Recording &recording,const vk::Bound &where) {
    for (const auto &page:recording.pages) {
        if (page.buffer!=where.buffer || !page.ptr || !page.memory || where.offset%4 ||
            where.offset>page.used || sizeof(Args)>page.used-where.offset) continue;
        return page.ptr+where.offset+offsetof(Args,instanceCount);
    }
    return nullptr;
}
}

bool Pending::arm(vk::BatchDraw &draw,PreparedBatch::Ticket ticket) {
    if (rejected || !cmd || !epoch || ticket.expired() || !draw.draw.count || !draw.instances ||
        draw.start || draw.indirect.buffer || draw.nonIndexed || litEnded || copyPass) return false;
    Args args{draw.draw.count,draw.instances,draw.draw.first,draw.draw.base,0};
    auto where=vk::stream(cmd,{reinterpret_cast<const unsigned char *>(&args),sizeof(args)});
    if (!where.buffer) return false;
    tickets.push_back(std::move(ticket));
    fallback.push_back(where);
    draw.indirect=where;
    return true;
}

bool Pending::submit(const LiveBindings &live,const BatchTarget &target,const vk::Loader &api) {
    if (rejected || submitted || !litEnded || !copyPass || copyPass!=litPass+1 || tickets.empty() || tickets.size()!=fallback.size() || !epoch ||
        frame!=target.frame || colour!=target.color || depth!=target.depth ||
        colourView!=target.colorView || depthView!=target.depthView.view) return false;
    auto state=live.commands.find(cmd);
    auto recording=live.recordings.find(cmd);
    if (state==live.commands.end() || state->second.restore.epoch!=epoch || recording==live.recordings.end() ||
        !current(live.descriptors)) return false;
    std::vector<unsigned char *> args;
    args.reserve(fallback.size());
    for (const auto &b:fallback) {
        auto *p=instance_count(recording->second,b);
        if (!p) return false;
        args.push_back(p);
    }
    PreparedBatch::Token job;
    if (PreparedBatch::prepare(job,cmd,live,tickets,target,api)!=VK_SUCCESS ||
        !job.submit(cmd,live,target)) return false;
    submitted=true;
    const u32 zero=0;
    for (auto *p:args) std::memcpy(p,&zero,sizeof(zero));
    return true;
}
} // namespace ef::ttl
