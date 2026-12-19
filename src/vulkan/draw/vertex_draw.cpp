#include "packet.h"
#include "vulkan/runtime_state.h"
#include "vulkan/frame/frame.h"
#include <algorithm>

namespace ef::vk {
// Only geometry selectors require a readable VB0. A shader can generate
// its own full-screen triangle without any vertex input bindings.
static std::optional<u32> vertex_hash(const CommandState &s,const GraphicsPipeline &pipeline,u32 first,u32 count) {
    if (!pipeline.fixed || !pipeline.perVertex[0]) return {};
    const auto stride=pipeline.dynamicStride?s.strides[0]:pipeline.stride[0];
    const auto vb=s.vb[0];
    auto buffer=rt->buffers.find(vb.buffer);
    if (buffer==rt->buffers.end() || !stride || stride>UINT32_MAX || vb.offset>=buffer->second.size) return {};
    auto size=buffer->second.size-vb.offset;
    if (s.sized[0]) size=std::min(size,s.sizes[0]);
    if (uint64_t(first)+count>size/stride) return {};
    auto window=game_view({vb.buffer,vb.offset+first*stride},count*stride,u32(stride),0,&s);
    auto bytes=window.read();
    if (bytes.size()!=count*stride) return {};
    return mapped_crc(bytes.data(),bytes.size());
}

bool vertex_draw(VkCommandBuffer cmd,CommandState &s,u32 count,u32 instances,u32 first,u32 start,uint64_t hunt,bool indirect) {
    if (!count || !instances || first>INT_MAX) return false;
    const DrawArgs args{0,0,int(first),instances,start,count};
    const auto wanted=rt->scripts.wants_draw(args);
    if (!wanted && !rt->shader_watch()) return false;
    auto it=rt->pipelines.find(s.pipeline);
    if (it==rt->pipelines.end()) return false;
    try {
        const auto hash=wanted?vertex_hash(s,it->second,first,count):std::optional<u32>{};
        if (!it->second.shader_commands(rt->scripts.follow_active()) && (!hash || !rt->scripts.interested(*hash,args))) return false;
        rt->clock.drew=true;
        if (rt->clock.before_script(GetTickCount64())) end_frame('D');
        s.lastScript=rt->clock.lastScript;
        return scripted_draw(cmd,s,hash.value_or(0),args,hunt,indirect);
    } catch (...) {
        if (hunt) rt->hunting.resolve(hunt,{"fallback","exception"});
        ++rt->metrics.fallback;return false;
    }
}
} // namespace ef::vk
