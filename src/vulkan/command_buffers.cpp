#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include <algorithm>

namespace ef::vk {
VkResult VKAPI_CALL onAllocateCommandBuffers(VkDevice d, const VkCommandBufferAllocateInfo *i, VkCommandBuffer *commands) {
    auto r = api.AllocateCommandBuffers(d, i, commands);
    if (r == VK_SUCCESS && d == active.load()) {
        std::unique_lock lock(rt->guard);
        for (u32 n = 0; n < i->commandBufferCount; ++n) rt->pools[commands[n]] = i->commandPool;
    }
    return r;
}
void VKAPI_CALL onFreeCommandBuffers(VkDevice d, VkCommandPool pool, u32 count, const VkCommandBuffer *commands) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        for (u32 n = 0; n < count; ++n) {
            reset_recording(commands[n],true);
            rt->commands.erase(commands[n]);
            rt->pools.erase(commands[n]);
        }
    }
    api.FreeCommandBuffers(d, pool, count, commands);
}
void VKAPI_CALL onDestroyCommandPool(VkDevice d, VkCommandPool pool, const VkAllocationCallbacks *a) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        std::erase_if(rt->pools, [pool](const auto &entry) {
            if (entry.second != pool) return false;
            reset_recording(entry.first,true);
            rt->commands.erase(entry.first);
            return true;
        });
    }
    api.DestroyCommandPool(d, pool, a);
}
VkResult VKAPI_CALL onResetCommandPool(VkDevice d,VkCommandPool pool,VkCommandPoolResetFlags flags) {
    auto r=api.ResetCommandPool(d,pool,flags);
    if (d==active.load() && r==VK_SUCCESS) {
        std::unique_lock lock(rt->guard);
        for (auto &[cmd,bound]:rt->pools) if (bound==pool) {
            reset_recording(cmd,(flags&VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT)!=0);
            rt->commands.erase(cmd);
        }
    }
    return r;
}
VkResult VKAPI_CALL onResetCommandBuffer(VkCommandBuffer cmd,VkCommandBufferResetFlags flags) {
    auto result=api.ResetCommandBuffer(cmd,flags);
    if (result==VK_SUCCESS && active.load()) {
        std::unique_lock lock(rt->guard);
        reset_recording(cmd,(flags&VK_COMMAND_BUFFER_RESET_RELEASE_RESOURCES_BIT)!=0);
        rt->commands.erase(cmd);
    }
    return result;
}
VkResult VKAPI_CALL onBeginCommandBuffer(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *i) {
    auto r = api.BeginCommandBuffer(cmd, i);
    if (r == VK_SUCCESS && active.load()) {
        std::unique_lock lock(rt->guard);
        reset_recording(cmd,false);
        rt->commands[cmd] = {};
        if ((i->flags&VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT) && i->pInheritanceInfo)
            bind_framebuffer(rt->commands[cmd],i->pInheritanceInfo->framebuffer,nullptr);
    }
    return r;
}
void VKAPI_CALL onCmdBindPipeline(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipeline p) {
    if (point == VK_PIPELINE_BIND_POINT_GRAPHICS && track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        auto &state=rt->commands[cmd];
        state.pipeline=p;
        if (state.raster.any() || state.blendConstants) {
            const auto it=rt->pipelines.find(p);
            state.raster.bind(it==rt->pipelines.end()?RasterRequirements{}:it->second.raster);
            if (it==rt->pipelines.end() || !it->second.dynamicBlend) state.blendConstants.reset();
        }
    }
    api.CmdBindPipeline(cmd, point, p);
}
void VKAPI_CALL onCmdSetBlendConstants(VkCommandBuffer cmd,const float values[4]) {
    if (track_meshes.load(std::memory_order_relaxed)) {
        std::unique_lock lock(rt->guard);
        auto state=rt->commands.find(cmd);
        if (state!=rt->commands.end()) std::copy_n(values,4,state->second.blendConstants.emplace().begin());
    }
    api.CmdSetBlendConstants(cmd,values);
}
void VKAPI_CALL onCmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkIndexType type) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &s = rt->commands[cmd];
        s.ib = {b, off};
        s.type = type;
        s.indexSize=0;
    }
    api.CmdBindIndexBuffer(cmd, b, off, type);
}
void onCmdBindIndexBuffer2(PFN_vkCmdBindIndexBuffer2 next,VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkDeviceSize size, VkIndexType type) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &s=rt->commands[cmd];
        s.ib={b,off}; s.type=type; s.indexSize=size;
        s.bindIndex2=next;
    }
    next(cmd, b, off, size, type);
}
void VKAPI_CALL onCmdBindVertexBuffers(VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b, const VkDeviceSize *o) {
    if (track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        auto &s = rt->commands[cmd];
        for (u32 i = 0; i < n && i + first < s.vb.size(); ++i) {
            s.vb[first+i] = {b[i], o[i]};s.sized[first+i]=false;
        }
    }
    api.CmdBindVertexBuffers(cmd, first, n, b, o);
}
void onCmdBindVertexBuffers2(PFN_vkCmdBindVertexBuffers2 next,VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b,
        const VkDeviceSize *off, const VkDeviceSize *sizes, const VkDeviceSize *strides) {
    if (track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        auto &s=rt->commands[cmd];
        for (u32 i=0;i<n && first+i<s.vb.size();++i) {
            s.vb[first+i]={b[i],off[i]};
            s.sized[first+i]=sizes!=nullptr;
            if (sizes) s.sizes[first+i]=sizes[i];
            if (strides) {s.strides[first+i]=strides[i];s.dynamicStride[first+i]=true;}
        }
        s.bindVertices2=next;
        s.dynamicBindings=std::any_of(s.sized.begin(),s.sized.end(),[](bool v){return v;});
    }
    next(cmd, first, n, b, off, sizes, strides);
}
void onCmdExecuteCommands(PFN_vkCmdExecuteCommands next,VkCommandBuffer cmd,u32 count,const VkCommandBuffer *children) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &parent=rt->commands[cmd];
        parent.raster={};
        parent.blendConstants.reset();
        for (u32 i=0;i<count;++i) {
            auto found=rt->commands.find(children[i]);
            if (found==rt->commands.end() || children[i]==cmd) continue;
            parent.indexed+=found->second.indexed;
            parent.lastScript=std::max(parent.lastScript,found->second.lastScript);
            if (const auto &child=found->second.indices) {
                auto &writes=index_commands(parent).writes;
                writes.insert(writes.end(),child->writes.begin(),child->writes.end());
            }
            const auto &checks=found->second.instances;
            if (!checks.empty() && parent.instances.size()<512)
                parent.instances.insert(parent.instances.end(),checks.begin(),checks.end());
        }
    }
    next(cmd,count,children);
}
} // namespace ef::vk
