#include "context.h"
#include <algorithm>

namespace ef {
// Confirm the actual descriptor layout after script aliases have resolved.
// Both directions use separate descriptor sets for the whole submission.
std::optional<size_t> Kernels::Impl::reverse_bindings(Kernel &k,const Compute &cs,
    std::vector<VkWriteDescriptorSet> writes,std::span<VkDescriptorBufferInfo> infos,VkDeviceSize bytes) {
    const auto &plan=cs.iterations;
    if (!k.slots.replayable || plan.count<4 || plan.count>64 || plan.count%2 ||
        plan.input>=cs.inputs.size() || plan.output>=cs.uav.size() || writes.size()!=k.slots.bindings.size()) return {};
    const auto &a=cs.inputs[plan.input],&b=cs.uav[plan.output];
    auto writable=[](const View &v) {
        return v.data && !v.data->image && !v.data->mapped && v.data->bytes && v.data->file.empty() &&
               v.data->stride && v.size() && !(v.size()%v.data->stride);
    };
    if (!writable(a) || !writable(b) || a.data->bytes==b.data->bytes ||
        a.data->stride!=b.data->stride || a.size()!=b.size()) return {};
    auto aliases=[&](const View &v) {
        return v.data && (v.data->mapped || v.data->bytes==a.data->bytes || v.data->bytes==b.data->bytes);
    };
    size_t read=writes.size(),write=writes.size();
    u32 storage=0,uniform=0;
    for (size_t i=0;i<writes.size();++i) {
        const auto &r=k.slots.bindings[i];
        if (r.descriptors!=1 || !writes[i].pBufferInfo) return {};
        if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.binding<16) {
            if (r.binding!=15 && aliases(cs.cb[r.binding])) return {};
            ++uniform;
            continue;
        }
        if (r.type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) return {};
        ++storage;
        if (r.binding==32+plan.input || r.binding==192+plan.output) {
            const auto &info=*writes[i].pBufferInfo;
            if (info.buffer!=scratch || info.range!=a.size() || r.stride!=a.data->stride ||
                (r.packedStride && r.packedStride==a.data->stride)) return {};
            if (r.binding<192) read=i;else write=i;
        } else if (r.binding<32 || r.binding>=160 || !r.readOnly || aliases(cs.inputs[r.binding-32])) return {};
    }
    if (read>=writes.size() || write>=writes.size() || !k.slots.bindings[read].readOnly ||
        k.slots.bindings[write].readOnly) return {};
    if (!k.reverse) {
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,storage},
                                      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,uniform}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=1;pi.poolSizeCount=uniform?2:1;pi.pPoolSizes=sizes;
        VkDescriptorPool pool{};
        if (CreateDescriptorPool(d,&pi,nullptr,&pool)!=VK_SUCCESS) return {};
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&k.descriptors;
        VkDescriptorSet set{};
        if (AllocateDescriptorSets(d,&alloc,&set)!=VK_SUCCESS) {
            DestroyDescriptorPool(d,pool,nullptr);
            return {};
        }
        k.reversePool=pool;k.reverse=set;
    }
    local.bytes=0;
    if (a.size()%4==0 && reserve_iterations(bytes)) {
        local.bytes=bytes;
        for (auto &info:infos) if (info.buffer==scratch) info.buffer=local.buffer;
        local.outputs[0]={infos[read].offset,infos[read].offset,infos[read].range};
        local.outputs[1]={infos[write].offset,infos[write].offset,infos[write].range};
    }
    for (auto &w:writes) w.dstSet=k.reverse;
    std::swap(writes[read].pBufferInfo,writes[write].pBufferInfo);
    UpdateDescriptorSets(d,u32(writes.size()),writes.data(),0,nullptr);
    return read;
}

void Kernels::Impl::record_iterations(const Kernel &k,const Compute &cs,u32 count) {
    constexpr auto stage=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkMemoryBarrier step{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    step.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    step.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    for (u32 i=0;i<count;++i) {
        if (i) CmdPipelineBarrier(cmd,stage,stage,0,1,&step,0,nullptr,0,nullptr);
        const auto set=i%2?k.reverse:k.set;
        CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.layout,0,1,&set,0,nullptr);
        CmdDispatch(cmd,cs.groups[0],cs.groups[1],cs.groups[2]);
    }
}
}
