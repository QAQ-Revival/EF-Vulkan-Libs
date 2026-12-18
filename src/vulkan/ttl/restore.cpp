#include "restore.h"
#include "vulkan/hooks.h"
#include <cmath>
#include <cstring>

namespace ef::ttl {
using vk::RasterMode;

bool Restore::capture(VkCommandBuffer cmd,const LiveBindings &live,VkDevice device,u32 overwritten) {
    auto found=live.commands.find(cmd);
    if (found==live.commands.end() || !found->second.restore.epoch || !overwritten || overwritten>>16) return false;
    const auto &s=found->second;
    auto p=live.pipelines.find(s.pipeline);
    if (p==live.pipelines.end() || !p->second.restore.serial || !p->second.layout ||
        p->second.layout->d!=device) return false;
    pipeline=vk::game_pipeline(s.pipeline);layout=p->second.layout;
    base=layout->layout;count=layout->restoreSets;
    fixed=p->second.restore;trace=s.restore;
    touched=overwritten|fixed.vertices|trace.strides;
    if (touched>>16) return false;
    ib=s.ib;type=s.type;indexSize=s.indexSize;index2=s.bindIndex2;
    vb=s.vb;sizes=s.sizes;sized=s.sized;strides=s.strides;vertices2=s.bindVertices2;
    raster=s.raster;
    blend=s.blendConstants;
    sets=s.sets; // Includes every original dynamic offset. No borrowed arrays.
    return current(cmd,live);
}

bool Restore::current(VkCommandBuffer cmd,const LiveBindings &live) const noexcept {
    auto found=live.commands.find(cmd);
    if (found==live.commands.end() || !pipeline || !layout || !base || layout->layout!=base ||
        layout->restoreSets!=count ||
        !layout->restoreId || layout->restoreId!=trace.layout || !trace.epoch) return false;
    const auto &s=found->second;
    if (s.restore.epoch!=trace.epoch || s.restore.revision!=trace.revision ||
        s.pipeline!=pipeline || s.restore.pipeline!=fixed.serial || s.restore.layout!=trace.layout) return false;
    auto it=live.pipelines.find(pipeline);
    if (it==live.pipelines.end()) return false;
    const auto &g=it->second;
    if (blend.has_value()!=fixed.blend || g.restore.blend!=fixed.blend || g.dynamicBlend!=fixed.blend ||
        s.blendConstants.has_value()!=fixed.blend ||
        (blend && std::memcmp(blend->data(),s.blendConstants->data(),4*sizeof(float)))) return false;
    if (!g.fixed || g.dynamicDepth || g.layout!=layout || !g.restore.serial ||
        g.restore.serial!=fixed.serial || g.restore.topology!=fixed.topology ||
        g.restore.vertices!=fixed.vertices || g.dynamicStride!=fixed.stride || g.restore.stride!=fixed.stride ||
        g.restore.raster.viewport!=fixed.raster.viewport || g.restore.raster.scissor!=fixed.raster.scissor ||
        g.raster.viewport!=fixed.raster.viewport || g.raster.scissor!=fixed.raster.scissor) return false;
    return geometry(live,s) && descriptors(live,s) && rasterState(s);
}

bool Restore::rasterState(const vk::CommandState &s) const noexcept {
    const auto &v=raster.viewport.value;
    const auto &other=s.raster.viewport.value;
    const auto &r=raster.scissor.value;
    const auto &box=s.raster.scissor.value;
    if (raster.viewport.mode!=fixed.raster.viewport || raster.scissor.mode!=fixed.raster.scissor ||
        s.raster.viewport.mode!=raster.viewport.mode || s.raster.scissor.mode!=raster.scissor.mode) return false;
    if (raster.viewport.mode!=RasterMode::Fixed) {
        if (raster.viewport.mode==RasterMode::Dynamic ?
            !trace.viewport || trace.viewport!=s.restore.viewport :
            !trace.viewportCount || trace.viewportCount!=s.restore.viewportCount) return false;
        if (v.x!=other.x || v.y!=other.y || v.width!=other.width || v.height!=other.height ||
            v.minDepth!=other.minDepth || v.maxDepth!=other.maxDepth || !std::isfinite(v.x) ||
            !std::isfinite(v.y) || !std::isfinite(v.width) || !std::isfinite(v.height) ||
            !std::isfinite(v.minDepth) || !std::isfinite(v.maxDepth) || v.width<=0 || v.height==0) return false;
    }
    if (raster.scissor.mode!=RasterMode::Fixed) {
        if (raster.scissor.mode==RasterMode::Dynamic ?
            !trace.scissor || trace.scissor!=s.restore.scissor :
            !trace.scissorCount || trace.scissorCount!=s.restore.scissorCount) return false;
        if (r.offset.x!=box.offset.x || r.offset.y!=box.offset.y || r.extent.width!=box.extent.width ||
            r.extent.height!=box.extent.height || r.offset.x<0 || r.offset.y<0 ||
            r.extent.width>u32(INT32_MAX-r.offset.x) || r.extent.height>u32(INT32_MAX-r.offset.y)) return false;
    }
    return true;
}

void Restore::emit(VkCommandBuffer cmd,const vk::Loader &api) const noexcept {
    // The original pipeline reinstates all fixed state, including topology.
    api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    for (u32 i=0;i<count;++i) {
        const auto &set=sets[i];
        api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,base,
            i,1,&set.set,u32(set.offsets.size()),set.offsets.data());
    }
    if (trace.index2) index2(cmd,ib.buffer,ib.offset,indexSize,type);
    else api.CmdBindIndexBuffer(cmd,ib.buffer,ib.offset,type);
    for (u32 i=0;i<vb.size();++i) if (touched&(1u<<i)) {
        const bool stride=(trace.strides&(1u<<i))!=0;
        if (sized[i] || stride) vertices2(cmd,i,1,&vb[i].buffer,&vb[i].offset,
            sized[i]?&sizes[i]:nullptr,stride?&strides[i]:nullptr);
        else api.CmdBindVertexBuffers(cmd,i,1,&vb[i].buffer,&vb[i].offset);
    }
    if (raster.viewport.mode==RasterMode::Dynamic) trace.viewport(cmd,0,1,&raster.viewport.value);
    if (raster.viewport.mode==RasterMode::WithCount) trace.viewportCount(cmd,1,&raster.viewport.value);
    if (raster.scissor.mode==RasterMode::Dynamic) trace.scissor(cmd,0,1,&raster.scissor.value);
    if (raster.scissor.mode==RasterMode::WithCount) trace.scissorCount(cmd,1,&raster.scissor.value);
    if (blend) api.CmdSetBlendConstants(cmd,blend->data());
}
}
