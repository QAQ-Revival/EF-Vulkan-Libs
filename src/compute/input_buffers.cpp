#include "context.h"
#include <algorithm>
#include <cstring>

namespace ef {
void Kernels::Impl::clear_views() {
    for (auto view:views) if (view) DestroyBufferView(d,view,nullptr);
    views.clear();
}
void Kernels::Impl::clear_buffer() {
    clear_views();
    if (mapped) UnmapMemory(d,memory);
    if (scratch) DestroyBuffer(d,scratch,nullptr);
    if (memory) FreeMemory(d,memory,nullptr);
    mapped=nullptr;scratch=nullptr;memory=nullptr;capacity=0;
}
void Kernels::Impl::clear_sparse() {
    if (sparse.mapped) UnmapMemory(d,sparse.memory);
    if (sparse.buffer) {
        recent.invalidate(sparse.buffer);
        DestroyBuffer(d,sparse.buffer,nullptr);
    }
    if (sparse.memory) FreeMemory(d,sparse.memory,nullptr);
    sparse={};
}

bool Kernels::Impl::host_buffer(const VkBufferCreateInfo &bi,VkMemoryPropertyFlags preferred,
                 VkBuffer &buffer,VkDeviceMemory &allocation,unsigned char *&ptr) {
    if (CreateBuffer(d,&bi,nullptr,&buffer)!=VK_SUCCESS) return false;
    VkMemoryRequirements r{};
    GetBufferMemoryRequirements(d,buffer,&r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=r.size;
    constexpr auto host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (u32 pass=0;pass<2;++pass) for (u32 i=0;i<properties.memoryTypeCount;++i) {
        auto flags=properties.memoryTypes[i].propertyFlags;
        if (!(r.memoryTypeBits&(1u<<i)) || (flags&host)!=host || (!pass && !(flags&preferred))) continue;
        ai.memoryTypeIndex=i;
        VkDeviceMemory result{};
        if (AllocateMemory(d,&ai,nullptr,&result)!=VK_SUCCESS) continue;
        allocation=result;
        if (BindBufferMemory(d,buffer,allocation,0)!=VK_SUCCESS ||
            MapMemory(d,allocation,0,bi.size,0,reinterpret_cast<void **>(&ptr))!=VK_SUCCESS) return false;
        return true;
    }
    return false;
}
bool Kernels::Impl::allocate(size_t size) {
    if (size<=capacity) return true;
    if (size>512ull*1024*1024) return false;
    clear_buffer();
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size=std::max<size_t>((size+65535)&~size_t(65535),1<<20);
    bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|
        VK_BUFFER_USAGE_TRANSFER_DST_BIT|
        VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
    if (!host_buffer(bi,VK_MEMORY_PROPERTY_HOST_CACHED_BIT,scratch,memory,mapped)) return false;
    capacity=size_t(bi.size);
    return true;
}
void Kernels::Impl::release_input(StaticInput &input) {
    if (input.buffer) recent.invalidate(input.buffer);
    if (input.buffer) DestroyBuffer(d,input.buffer,nullptr);
    if (input.memory) FreeMemory(d,input.memory,nullptr);
    staticBytes-=input.bytes;
}
// Large, zero-padded SRVs (notably merged skeletons) retain their
// full descriptor range. Refill the active prefix after a mutation.
// The compute fence completes before the next dispatch is prepared.
VkBuffer Kernels::Impl::sparse_input(const View &v,std::span<const unsigned char> bytes) {
    if (!v.data || v.data->mapped || bytes.size()<(512u<<10) || bytes.size()>(8u<<20) ||
        v.data->zeroFrom>=v.offset+bytes.size()) return {};
    if (sparse.buffer && sparse.revision==v.data->revision && sparse.offset==v.offset &&
        sparse.length==bytes.size() && sparse.source.lock()==v.data) {
        sparse.lastUse=serial;
        ++stats.sparseHits;
        stats.sparseBytesSaved+=bytes.size();
        return sparse.buffer;
    }
    // Another binding of this dispatch still needs the earlier data.
    if (sparse.lastUse==serial) return {};
    if (bytes.size()>sparse.capacity) {
        clear_sparse();
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=bytes.size();bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (!host_buffer(bi,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,sparse.buffer,sparse.memory,sparse.mapped)) {
            clear_sparse();
            return {};
        }
        sparse.capacity=bytes.size();
    } else recent.invalidate(sparse.buffer);
    const auto prefix=v.data->zeroFrom>v.offset?v.data->zeroFrom-v.offset:0;
    sparse.ranges.rewind();
    const auto written=sparse.ranges.put(sparse.mapped,0,sparse.capacity,bytes.first(prefix));
    sparse.source=v.data;sparse.revision=v.data->revision;
    sparse.offset=v.offset;sparse.length=bytes.size();sparse.lastUse=serial;
    ++stats.sparseUploads;
    stats.inputBytes+=written;
    if (written<bytes.size()) stats.sparseBytesSaved+=bytes.size()-written;
    return sparse.buffer;
}
VkBuffer Kernels::Impl::resident(const View &v,std::span<const unsigned char> bytes) {
    constexpr size_t limit=128ull<<20;
    if (!v.data || v.data->file.empty() || v.offset || v.length || v.data->mapped || v.data->revision ||
        bytes.size()<(512u<<10) || bytes.size()>limit) return {};
    if (auto found=staticInputs.find(v.data->file); found!=staticInputs.end()) {
        if (found->second.bytes!=bytes.size()) return {};
        found->second.lastUse=serial;
        ++stats.staticHits;
        stats.staticBytesSaved+=bytes.size();
        return found->second.buffer;
    }
    // The previous dispatch completed at its fence. Inputs selected
    // earlier for this dispatch must live until the next fence.
    while (staticBytes+bytes.size()>limit) {
        auto oldest=std::min_element(staticInputs.begin(),staticInputs.end(),
            [](const auto &a,const auto &b){return a.second.lastUse<b.second.lastUse;});
        if (oldest==staticInputs.end() || oldest->second.lastUse==serial) return {};
        release_input(oldest->second);
        staticInputs.erase(oldest);
    }
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size=bytes.size();bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    auto &input=staticInputs[v.data->file];
    unsigned char *ptr{};
    if (!host_buffer(bi,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,input.buffer,input.memory,ptr)) {
        release_input(input);
        staticInputs.erase(v.data->file);
        return {};
    }
    memcpy(ptr,bytes.data(),bytes.size());
    UnmapMemory(d,input.memory);
    input.bytes=bytes.size();
    input.lastUse=serial;
    staticBytes+=bytes.size();
    ++stats.staticUploads;
    return input.buffer;
}
} // namespace ef
