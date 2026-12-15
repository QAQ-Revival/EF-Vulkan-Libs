#include "packet.h"
#include "vulkan/runtime_state.h"
#include "vulkan/frame/frame.h"
#include <algorithm>

namespace ef::vk {
// Called under the same command-state lock as hunting. A non-indexed
// selector matches the exact VB0 interval used by this vkCmdDraw.
bool vertex_draw(VkCommandBuffer cmd,CommandState &s,u32 count,u32 instances,u32 first,u32 start,uint64_t hunt) {
    if (!count || !instances || first>INT_MAX) return false;
    const DrawArgs args{0,0,int(first),instances,start,count};
    if (!rt->scripts.wants_draw(args)) return false;
    auto it=rt->pipelines.find(s.pipeline);
    if (it==rt->pipelines.end() || !it->second.fixed || !it->second.perVertex[0]) return false;
    const auto &pipeline=it->second;
    const auto stride=pipeline.dynamicStride?s.strides[0]:pipeline.stride[0];
    const auto vb=s.vb[0];
    auto buffer=rt->buffers.find(vb.buffer);
    if (buffer==rt->buffers.end() || !stride || stride>UINT32_MAX || vb.offset>=buffer->second.size) return false;
    auto size=buffer->second.size-vb.offset;
    if (s.sized[0]) size=std::min(size,s.sizes[0]);
    if (uint64_t(first)+count>size/stride) return false;
    try {
        auto window=game_view({vb.buffer,vb.offset+first*stride},count*stride,u32(stride),0,&s);
        auto bytes=window.read();
        if (bytes.size()!=count*stride) return false;
        // Inline copies may change again before this command buffer is submitted.
        const auto hash=mapped_crc(bytes.data(),bytes.size());
        if (!rt->scripts.interested(hash,args)) return false;
        rt->clock.drew=true;
        if (rt->clock.before_script(GetTickCount64())) end_frame('D');
        s.lastScript=rt->clock.lastScript;
        return scripted_draw(cmd,s,hash,args,hunt);
    } catch (...) {
        if (hunt) rt->hunting.resolve(hunt,{"fallback","exception"});
        ++rt->metrics.fallback;return false;
    }
}
} // namespace ef::vk
