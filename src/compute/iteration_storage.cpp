#include "context.h"

namespace ef {
// One private compute queue dispatch is live at a time. Only the initial
// inputs cross to device memory and the two final output ranges return.
void Kernels::Impl::release_iterations() {
    if (local.buffer) DestroyBuffer(d,local.buffer,nullptr);
    if (local.memory) FreeMemory(d,local.memory,nullptr);
    local={};
}

bool Kernels::Impl::reserve_iterations(VkDeviceSize bytes) {
    constexpr VkDeviceSize limit=64ull<<20;
    if (!allowLocal || bytes<(64u<<10) || bytes>limit) return false;
    if (bytes<=local.capacity) return true;
    release_iterations();
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=(bytes+65535)&~VkDeviceSize(65535);
    info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer{};
    if (CreateBuffer(d,&info,nullptr,&buffer)!=VK_SUCCESS) return false;
    VkMemoryRequirements needs{};
    GetBufferMemoryRequirements(d,buffer,&needs);
    if (needs.size<=limit) for (u32 i=0;i<properties.memoryTypeCount;++i) {
        auto flags=properties.memoryTypes[i].propertyFlags;
        if (!(needs.memoryTypeBits&(1u<<i)) || !(flags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ||
            (flags&(VK_MEMORY_PROPERTY_PROTECTED_BIT|VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT))) continue;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=needs.size;alloc.memoryTypeIndex=i;
        VkDeviceMemory memory{};
        if (AllocateMemory(d,&alloc,nullptr,&memory)!=VK_SUCCESS) continue;
        if (BindBufferMemory(d,buffer,memory,0)==VK_SUCCESS) {
            local.buffer=buffer;local.memory=memory;local.capacity=info.size;
            return true;
        }
        FreeMemory(d,memory,nullptr);
    }
    DestroyBuffer(d,buffer,nullptr);
    return false;
}

void Kernels::Impl::transfer_iterations(bool upload) {
    constexpr auto shader=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    if (upload) {
        VkBufferCopy region{0,0,local.bytes};
        CmdCopyBuffer(cmd,scratch,local.buffer,1,&region);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_UNIFORM_READ_BIT|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        CmdPipelineBarrier(cmd,transfer,shader,0,1,&barrier,0,nullptr,0,nullptr);
    } else {
        barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        CmdPipelineBarrier(cmd,shader,transfer,0,1,&barrier,0,nullptr,0,nullptr);
        CmdCopyBuffer(cmd,local.buffer,scratch,2,local.outputs);
        ++stats.localBatches;
    }
}
}
