#include "vulkan/runtime_state.h"
#include "analysis/indirect_capture.h"
#include <algorithm>
#include <cstring>
#include <bit>

namespace ef::vk {
void reset_recording(VkCommandBuffer cmd, bool free) {
    auto it=rt->recordings.find(cmd);
    if (it==rt->recordings.end()) return;
    if (it->second.arguments) retire_indirect(it->second);
    if (it->second.luminance) retire_luminance(it->second);
    for (auto pool:it->second.descriptors) api.DestroyDescriptorPool(rt->device,pool,nullptr);
    it->second.descriptors.clear();
    for (const auto &[_,view]:it->second.texelViews) api.DestroyBufferView(rt->device,view,nullptr);
    it->second.texelViews.clear();
    it->second.replay.reset();
    retire_transparency(it->second);
    it->second.setPools.clear();
    it->second.effects={};
    it->second.scratch.clear();
    it->second.scene.reset();
    it->second.pins.clear();
    it->second.snapshots.clear();
    for (auto &p:it->second.pages) {
        const auto history=p.ranges.memory();
        if (free) {
            api.UnmapMemory(rt->device,p.memory);
            api.DestroyBuffer(rt->device,p.buffer,nullptr);
            api.FreeMemory(rt->device,p.memory,nullptr);
        } else {
            p.ranges.rewind();
            p.used=0;
        }
        if (history) rt->mirrors.account(history,free?0:p.ranges.memory());
    }
    if (free) rt->recordings.erase(it);
}

Bound stream(VkCommandBuffer cmd,std::span<const unsigned char> data,size_t minimum,bool compare) {
    if (data.empty() && !minimum) return {};
    auto &pages=rt->recordings[cmd].pages;
    const size_t size=(std::max(minimum,data.size())+255)&~size_t(255);
    auto put=[&](Page &p) {
        Bound b{p.buffer,p.used};
        const auto history=p.ranges.memory();
        const bool stable=compare && data.size()>=4096 && p.ranges.repeats(p.used,size);
        const auto budget=stable?rt->mirrors.allowance(rt->frame,history,data.size()):0;
        size_t saved{};
        const auto written=p.ranges.put(p.ptr,p.used,size,data,budget,&saved);
        if (history!=p.ranges.memory()) rt->mirrors.account(history,p.ranges.memory());
        rt->metrics.streamBytes+=written;
        rt->metrics.reusedZeros+=size-written-saved;
        rt->metrics.reusedBlocks+=saved;
        p.used+=size;
        return b;
    };
    for (auto &p:pages) if (size<=p.capacity-p.used) return put(p);
    Page p;
    p.capacity=std::max<size_t>(size,1024*1024);
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=p.capacity;
    info.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|
        VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
    auto d=rt->device;
    if (api.CreateBuffer(d,&info,nullptr,&p.buffer)!=VK_SUCCESS) return {};
    VkMemoryRequirements r;
    api.GetBufferMemoryRequirements(d,p.buffer,&r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=r.size;
    constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (u32 i=0;i<rt->memory.memoryTypeCount;++i) {
        if (!(r.memoryTypeBits & (1u<<i)) || (rt->memory.memoryTypes[i].propertyFlags&flags)!=flags) continue;
        ai.memoryTypeIndex=i;
        if (api.AllocateMemory(d,&ai,nullptr,&p.memory)!=VK_SUCCESS) continue;
        if (api.BindBufferMemory(d,p.buffer,p.memory,0)!=VK_SUCCESS ||
            api.MapMemory(d,p.memory,0,p.capacity,0,reinterpret_cast<void **>(&p.ptr))!=VK_SUCCESS) break;
        pages.push_back(std::move(p));
        return put(pages.back());
    }
    api.DestroyBuffer(d,p.buffer,nullptr);
    if (p.memory) api.FreeMemory(d,p.memory,nullptr);
    return {};
}

Bound snapshot(VkCommandBuffer cmd,const ef::View &v,size_t minimum,bool readOnly) {
    const auto bytes=v.read();
    if (!v.data || bytes.empty()) return {};
    if (v.data->mapped || bytes.size()<4096) return stream(cmd,bytes,minimum);
    auto &record=rt->recordings[cmd];
    auto key=std::make_tuple(v.data.get(),v.data->revision,v.offset,bytes.size(),minimum,readOnly);
    if (auto found=record.snapshots.find(key);found!=record.snapshots.end() && !found->second.source.expired()) {
        ++rt->metrics.cacheHits;
        return found->second.bound;
    }
    const auto end=v.data->zeroFrom;
    const auto active=end>v.offset?std::min(bytes.size(),end-v.offset):0;
    auto bound=stream(cmd,bytes.first(active),std::max(minimum,bytes.size()),readOnly);
    if (bound.buffer) {
        record.snapshots[key]={v.data,bound};
    }
    return bound;
}
} // namespace ef::vk
