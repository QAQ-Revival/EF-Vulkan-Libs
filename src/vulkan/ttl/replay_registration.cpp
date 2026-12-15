#include "replay.h"

namespace ef::ttl {
namespace {
bool describe(ReplayResources::Binding &dst,VkDescriptorType type,
              const VkDescriptorBufferInfo *buffer,const VkDescriptorImageInfo *image) {
    dst.type=type;
    switch (type) {
    case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
        if (!buffer || !buffer->buffer || !buffer->range || buffer->range==VK_WHOLE_SIZE) return false;
        dst.buffer=*buffer;
        return true;
    case VK_DESCRIPTOR_TYPE_SAMPLER:
        if (!image || !image->sampler) return false;
        dst.sampler=image->sampler;
        return true;
    case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
        if (!image || !image->sampler) return false;
        dst.sampler=image->sampler;
        [[fallthrough]];
    case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
        if (!image || !image->imageView) return false;
        dst.image={image->imageView,image->imageLayout};
        return true;
    default: return false;
    }
}
}

bool ReplayResources::rememberSet(VkDescriptorSet output,VkPipelineLayout layout,u32 slot,
    const vk::GameSet &source,std::span<const vk::Recording::Replacement> updates,
    VkDescriptorPool recordingPool,Pin owner) {
    sets.erase(output);
    if (!output || !layout || (!recordingPool && !owner) || !source.shape || !source.shape->replayBindings)
        return false;
    Set result{layout,slot,std::move(owner),{},recordingPool};
    return describeSet(result,source,updates) && sets.emplace(output,std::move(result)).second;
}

bool ReplayResources::describeSet(Set &result,const vk::GameSet &source,
                                  std::span<const vk::Recording::Replacement> updates) {
    if (!source.replayComplete || !source.shape || !source.shape->replayBindings) return false;
    result.shape=source.shape;
    auto next=updates.begin();
    u32 dynamicCount=0;
    for (const auto &decl:source.shape->bindings) {
        if (decl.descriptorCount!=1 || result.bindings.contains(decl.binding)) return false;
        if (vk::dynamic(decl.descriptorType)) {
            if (decl.dynamicFirst!=dynamicCount) return false;
            ++dynamicCount;
        }
        auto &dst=result.bindings[decl.binding];
        if (next!=updates.end() && next->binding==decl.binding) {
            if (next->type!=decl.descriptorType ||
                !describe(dst,next->type,&next->buffer,&next->image)) return false;
            dst.resourceStamp=next->gameSerial;
            ++next;
        } else {
            auto donor=source.values.find(decl.first);
            if (donor==source.values.end() || !describe(dst,decl.descriptorType,
                &donor->second.buffer,&donor->second.image)) return false;
            dst.resourceStamp=vk::buffer_type(dst.type)?donor->second.bufferStamp:donor->second.imageStamp;
        }
        if (dst.sampler) {
            // make_set keeps a combined binding's donor sampler even when
            // replacing the image view. Preserve its original creation epoch.
            const auto donor=source.values.find(decl.first);
            if (donor==source.values.end() || donor->second.image.sampler!=dst.sampler) return false;
            dst.samplerStamp=donor->second.samplerStamp;
        }
    }
    return next==updates.end() && dynamicCount==source.shape->dynamicCount;
}

bool ReplayResources::rememberEffect(VkDescriptorSet output,VkPipelineLayout layout,u32 slot,
    std::span<const VkWriteDescriptorSet> writes,VkDescriptorPool recordingPool,Pin owner) {
    sets.erase(output);
    if (!output || !layout || (!recordingPool && !owner) || writes.empty()) return false;
    Set result{layout,slot,std::move(owner),{},recordingPool};
    for (const auto &w:writes) {
        if (w.sType!=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET || w.pNext || w.dstSet!=output ||
            w.dstArrayElement || w.descriptorCount!=1 || w.dstBinding>3 ||
            result.bindings.contains(w.dstBinding) ||
            w.descriptorType!=(w.dstBinding?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) ||
            !describe(result.bindings[w.dstBinding],w.descriptorType,w.pBufferInfo,w.pImageInfo)) return false;
    }
    return sets.emplace(output,std::move(result)).second;
}

bool ReplayResources::proves(const vk::GraphicsPipeline &g,const Set &set) {
    // Use the original per-stage declarations, not just the D3D slot list.
    // Require every storage alias to be explicitly read-only in both views.
    std::set<u32> storage;
    for (auto io:{&g.vs,&g.ps}) for (const auto &reg:io->bindings) {
        if (reg.set!=set.slot) continue;
        auto it=set.bindings.find(reg.binding);
        if (it==set.bindings.end() || reg.descriptors!=1) return false;
        const auto &v=it->second;
        switch (reg.type) {
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
            if ((v.type!=reg.type && v.type!=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) ||
                v.buffer.range<reg.size) return false;
            break;
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
            if ((v.type!=reg.type && v.type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) ||
                !reg.readOnly || !reg.stride || !v.buffer.range || v.buffer.range%reg.stride ||
                v.buffer.range<reg.size) return false;
            if (std::none_of(io->t.begin(),io->t.end(),[&](const auto &r) {
                return r.id==reg.id && r.set==reg.set && r.binding==reg.binding && r.readOnly;
            })) return false;
            storage.insert(reg.binding);
            break;
        case VK_DESCRIPTOR_TYPE_SAMPLER:
            if (v.type!=reg.type || !v.sampler) return false;
            break;
        case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER: case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            if (v.type!=reg.type || !reg.sampled2D || reg.uintImage) return false;
            break;
        default: return false;
        }
    }
    for (const auto &[binding,entry]:set.bindings)
        if ((entry.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || entry.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) &&
            !storage.contains(binding)) return false;
    return true;
}
}
