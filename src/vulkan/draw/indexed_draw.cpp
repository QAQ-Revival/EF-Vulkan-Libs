#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "packet.h"
#include "vulkan/frame/frame.h"
#include <algorithm>

namespace ef::vk {
static bool replace(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    std::unique_lock lock(rt->guard,std::try_to_lock);
    if (!lock) {
        const auto waiting=std::chrono::steady_clock::now();
        lock.lock();
        const auto ns=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-waiting).count());
        ++rt->metrics.lockStalls;
        rt->metrics.lockWait.ns+=ns;
        rt->metrics.longestLockNs=std::max(rt->metrics.longestLockNs,ns);
    }
    sample_menu_key(GetTickCount64());
    rt->clock.drew=true;
    auto found = rt->commands.find(cmd);
    if (found == rt->commands.end()) return false;
    ++found->second.indexed;
    if (rt->uiProbe.sampling()) rt->uiProbe.observe(cmd,found->second,count,instances,first,base,start);
    const DrawArgs args{count,first,base,instances,start};
    const bool wanted=rt->scripts.wants_draw(args);
    if (!wanted && !rt->hunting.candidate(count,first,start)) return false;
    auto &s = found->second;
    auto inspect=[&](std::optional<u32> hash={}) {
        return rt->hunting.active() && rt->hunting.consider(s,{count,instances,first,start,base,true,hash});
    };
    const u32 width = s.type == VK_INDEX_TYPE_UINT16 ? 2 : s.type == VK_INDEX_TYPE_UINT32 ? 4 : 0;
    auto ib = rt->buffers.find(s.ib.buffer);
    if (!width || ib == rt->buffers.end()) return inspect();
    const auto offset=s.ib.offset+uint64_t(first)*width, bytes=uint64_t(count)*width;
    if (s.indexSize && (uint64_t(first)+count)*width>s.indexSize) return inspect();
    const auto local=local_indices(s);
    const auto data=local?local->read(offset,bytes):mapped_bytes({s.ib.buffer,offset},bytes);
    if (data.size()!=bytes) {if (wanted) ++rt->metrics.unmapped;return inspect();}
    if (wanted) ++rt->metrics.tested;
    // Unsubmitted contents must never populate the shared per-frame memo.
    const auto hash=(local || !wanted)?ef::crc32c(data.data(),data.size()):region_crc(ib->second,offset,data);
    if (inspect(hash)) return true;
    if (wanted && rt->scripts.interested(hash,args)) {
        if (rt->clock.before_script(GetTickCount64())) end_frame('D');
        s.lastScript=rt->clock.lastScript;
        try { return scripted_draw(cmd,s,hash,args); }
        catch (...) { ++rt->metrics.fallback;return false; }
    }
    return false;
}
void VKAPI_CALL onCmdDrawIndexed(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    ++rt->metrics.draws;
    if (!count || !instances || !active.load() || !replace(cmd, count, instances, first, base, start))
        api.CmdDrawIndexed(cmd, count, instances, first, base, start);
}
} // namespace ef::vk
