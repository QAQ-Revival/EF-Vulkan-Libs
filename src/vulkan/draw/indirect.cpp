#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "indirect.h"

namespace ef::vk {
namespace {
bool wanted(const VkDrawIndexedIndirectCommand &d) {
    return d.indexCount && d.instanceCount && rt->scripts.wants_draw(
        DrawArgs{d.indexCount,d.firstIndex,d.vertexOffset,d.instanceCount,d.firstInstance});
}
bool wanted(const VkDrawIndirectCommand &d) {
    return d.vertexCount && d.instanceCount && d.firstVertex<=INT_MAX && rt->scripts.wants_draw(
        DrawArgs{0,0,int(d.firstVertex),d.instanceCount,d.firstInstance,d.vertexCount});
}

template<class List>
bool decode(VkCommandBuffer cmd,Bound args,Bound counter,u32 count,u32 stride,List &draws) {
    if (!count || !track_meshes.load()) return false;
    std::unique_lock lock(rt->guard);
    auto &m=rt->metrics;
    ++m.indirectCalls;
    auto state=rt->commands.find(cmd);
    if (state==rt->commands.end()) return false;
    auto &s=state->second;
    rt->clock.drew=true;
    auto decode_args=[&] {
        if (!s.indices) return false;
        const auto &writes=s.indices->writes;
        if (counter.buffer) {
            auto it=rt->buffers.find(counter.buffer);
            if (it==rt->buffers.end() || !List::read_count(writes,it->second,counter,count)) return false;
            if (!count) return true;
        }
        auto it=rt->buffers.find(args.buffer);
        return it!=rt->buffers.end() && draws.load(writes,it->second,args,count,stride);
    };
    if (!decode_args()) {++m.indirectUnresolved;return false;}
    ++m.indirectKnown;
    if (!count) return false;
    auto pipeline=rt->pipelines.find(s.pipeline);
    if (pipeline==rt->pipelines.end() || !pipeline->second.fixed) return false;
    // Splitting a multi-draw changes the shader's DrawIndex. Leave the
    // entire command untouched if its value might be observed.
    auto &vs=pipeline->second.vs;
    if (count>1 && (vs.stage!=VK_SHADER_STAGE_VERTEX_BIT || vs.drawIndex)) {
        ++m.indirectDrawIndex;
        return false;
    }
    for (u32 i=0;i<count;++i) {
        if (wanted(draws[i])) {
            m.indirectDraws+=count;
            return true;
        }
    }
    return false;
}

bool expand(VkCommandBuffer cmd,Bound args,Bound counter,u32 count,u32 stride) {
    IndirectDraws draws;
    if (!decode(cmd,args,counter,count,stride,draws)) return false;
    for (u32 i=0;i<draws.count;++i) {
        const auto d=draws[i];
        onCmdDrawIndexed(cmd,d.indexCount,d.instanceCount,d.firstIndex,d.vertexOffset,d.firstInstance);
    }
    return true;
}

bool expand_vertices(VkCommandBuffer cmd,Bound args,Bound counter,u32 count,u32 stride) {
    if (!track_meshes.load() || !rt->watchVertices.load(std::memory_order_relaxed)) return false;
    VertexIndirectDraws draws;
    if (!decode(cmd,args,counter,count,stride,draws)) return false;
    for (u32 i=0;i<draws.count;++i) {
        const auto d=draws[i];
        onCmdDraw(api.CmdDraw,cmd,d.vertexCount,d.instanceCount,d.firstVertex,d.firstInstance);
    }
    return true;
}
}
void onCmdDrawIndirect(PFN_vkCmdDrawIndirect next,VkCommandBuffer cmd,VkBuffer args,
                       VkDeviceSize offset,u32 count,u32 stride) {
    if (!expand_vertices(cmd,{args,offset},{},count,stride)) next(cmd,args,offset,count,stride);
}
void onCmdDrawIndirectCount(PFN_vkCmdDrawIndirectCount next,VkCommandBuffer cmd,VkBuffer args,
                            VkDeviceSize offset,VkBuffer counter,VkDeviceSize countOffset,u32 maximum,u32 stride) {
    if (!expand_vertices(cmd,{args,offset},{counter,countOffset},maximum,stride))
        next(cmd,args,offset,counter,countOffset,maximum,stride);
}
void onCmdDrawIndexedIndirect(PFN_vkCmdDrawIndexedIndirect next,VkCommandBuffer cmd,VkBuffer args,
                              VkDeviceSize offset,u32 count,u32 stride) {
    if (!expand(cmd,{args,offset},{},count,stride)) next(cmd,args,offset,count,stride);
}
void onCmdDrawIndexedIndirectCount(PFN_vkCmdDrawIndexedIndirectCount next,VkCommandBuffer cmd,VkBuffer args,
                                   VkDeviceSize offset,VkBuffer countBuffer,VkDeviceSize countOffset,u32 maximum,u32 stride) {
    if (!expand(cmd,{args,offset},{countBuffer,countOffset},maximum,stride))
        next(cmd,args,offset,countBuffer,countOffset,maximum,stride);
}
} // namespace ef::vk
