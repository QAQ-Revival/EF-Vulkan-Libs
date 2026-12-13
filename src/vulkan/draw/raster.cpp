#include "vulkan/hooks.h"
#include "vulkan/runtime_state.h"
#include <type_traits>

namespace ef::vk {
namespace {
template<class T>
void set(VkCommandBuffer cmd,RasterValue<T> RecordedRaster::*field,u32 first,u32 count,const T *values,bool withCount) {
    if (!track_meshes.load(std::memory_order_relaxed)) return;
    if (!rt->watchRaster.load(std::memory_order_relaxed) &&
        !(std::is_same_v<T,VkViewport> && rt->watchViewport.load(std::memory_order_relaxed))) return;
    std::unique_lock lock(rt->guard);
    auto it=rt->commands.find(cmd);
    if (it!=rt->commands.end()) (it->second.raster.*field).set(first,count,values,withCount);
}
}

void onCmdSetViewport(PFN_vkCmdSetViewport next,VkCommandBuffer cmd,u32 first,u32 count,const VkViewport *values) {
    set(cmd,&RecordedRaster::viewport,first,count,values,false);
    next(cmd,first,count,values);
}
void onCmdSetViewportWithCount(PFN_vkCmdSetViewportWithCount next,VkCommandBuffer cmd,u32 count,const VkViewport *values) {
    set(cmd,&RecordedRaster::viewport,0,count,values,true);
    next(cmd,count,values);
}
void onCmdSetScissor(PFN_vkCmdSetScissor next,VkCommandBuffer cmd,u32 first,u32 count,const VkRect2D *values) {
    set(cmd,&RecordedRaster::scissor,first,count,values,false);
    next(cmd,first,count,values);
}
void onCmdSetScissorWithCount(PFN_vkCmdSetScissorWithCount next,VkCommandBuffer cmd,u32 count,const VkRect2D *values) {
    set(cmd,&RecordedRaster::scissor,0,count,values,true);
    next(cmd,count,values);
}
}
