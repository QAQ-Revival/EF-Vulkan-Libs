#include "replay.h"

namespace ef::ttl {
namespace {
struct PendingPool {
    VkDevice device;
    PFN_vkDestroyDescriptorPool destroy;
    VkDescriptorPool handle{};
    ~PendingPool() {if (handle) destroy(device,handle,nullptr);}
};
}

bool Replay::rewrite(vk::Recording &recording,const ReplayOwners &context,
                     std::span<ReplayResources::Set> base) {
    const auto &api=context.api;
    const auto device=pipeline->layout->d;
    if (base.empty() || base.size()!=sets.size() || !api.CreateDescriptorPool ||
        !api.DestroyDescriptorPool || !api.AllocateDescriptorSets || !api.UpdateDescriptorSets) return false;
    std::map<VkDescriptorType,u32> counts;
    std::vector<VkDescriptorSetLayout> layouts;
    size_t total=0;
    for (const auto &source:base) {
        if (source.slot!=layouts.size() || source.bindings.size()!=source.shape->bindings.size()) return false;
        layouts.push_back(source.shape->replica);
        for (const auto &decl:source.shape->bindings) {
            auto found=source.bindings.find(decl.binding);
            if (decl.descriptorCount!=1 || found==source.bindings.end() ||
                found->second.type!=decl.descriptorType) return false;
            ++counts[decl.descriptorType];++total;
        }
    }
    if (!total) return false;
    // No private GPU object is created before the draw and every binding
    // have passed their checks. Only these local copies are rewritten.
    for (auto &source:base) for (auto &[_,entry]:source.bindings) if (entry.sampler) {
        auto copy=context.samplers.acquire(device,entry.sampler,entry.samplerStamp);
        if (!copy) return false;
        entry.sampler=copy->get();
        owners.emplace_back(std::move(copy));
    }
    std::vector<VkDescriptorPoolSize> sizes;
    for (auto [type,n]:counts) sizes.push_back({type,n});
    VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    info.maxSets=u32(base.size());info.poolSizeCount=u32(sizes.size());info.pPoolSizes=sizes.data();
    VkDescriptorPool created{};
    if (api.CreateDescriptorPool(device,&info,nullptr,&created)!=VK_SUCCESS) return false;
    PendingPool poolGuard{device,api.DestroyDescriptorPool,created};
    std::vector<VkDescriptorSet> frozen(base.size());
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=created;alloc.descriptorSetCount=u32(layouts.size());alloc.pSetLayouts=layouts.data();
    if (api.AllocateDescriptorSets(device,&alloc,frozen.data())!=VK_SUCCESS) return false;
    std::vector<VkDescriptorImageInfo> images(total);
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(total);
    for (const auto &source:base) for (const auto &[binding,entry]:source.bindings) {
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=frozen[source.slot];write.dstBinding=binding;
        write.descriptorType=entry.type;write.descriptorCount=1;
        if (vk::buffer_type(entry.type)) write.pBufferInfo=&entry.buffer;
        else {
            auto &image=images[writes.size()];
            image={entry.sampler,entry.image.view,entry.image.layout};
            write.pImageInfo=&image;
        }
        writes.push_back(write);
    }
    api.UpdateDescriptorSets(device,u32(writes.size()),writes.data(),0,nullptr);
    recording.descriptors.push_back(created);
    poolGuard.handle=VK_NULL_HANDLE;
    for (size_t i=0;i<frozen.size();++i) sets[i].set=frozen[i];
    return true;
}
}
