#include "vulkan/runtime_state.h"
#include "packet.h"
#include "vulkan/resources/textures.h"
#include "vulkan/slot.h"
#include <algorithm>
#include <cstring>

namespace ef::vk {
ef::View binding_view(const CommandState &s,const GraphicsPipeline &layout,std::string_view name) {
    const bool vs=name.starts_with("vs-");
    const auto &stage=vs?layout.vs:layout.ps;
    const bool cb=name.starts_with("vs-cb") || name.starts_with("ps-cb");
    const auto &regs=cb?stage.cb:stage.t;
    int i=slot_of(name,cb?(vs?"vs-cb":"ps-cb"):(vs?"vs-t":"ps-t"));
    if (i<0 || size_t(i)>=regs.size()) return {};
    using Slots=ef::DrawSlots;
    const auto source=Slots::source_slot(cb?(vs?Slots::VertexConstants:Slots::PixelConstants):
        (vs?Slots::VertexViews:Slots::PixelViews),i);
    auto &r=regs[i];
    u32 dynamicOffset=0;
    auto *entry=descriptor(s,r,dynamicOffset);
    if (!entry) return {};
    if (entry->image.imageView) {
        auto vi=rt->desc.imageViews.find(entry->image.imageView);
        if (vi==rt->desc.imageViews.end()) return {};
        auto meta=rt->desc.images.find(vi->second.image);
        if (meta==rt->desc.images.end()) return {};
        auto image=std::make_shared<ef::Data>();
        image->identify_game_view(meta->second.serial);
        image->imageViewSerial=vi->second.serial;
        const auto &view=vi->second;
        image->width=std::max(1u,meta->second.width>>view.level);
        image->height=std::max(1u,meta->second.height>>view.level);image->image=true;
        image->format="dxgi"+std::to_string(vi->second.format?vi->second.format:meta->second.format);
        image->mips=std::min(view.levels,meta->second.mips-view.level);
        image->gamePixels=[handle=entry->image.imageView,id=view.serial,revision=meta->second.revision](ef::ImagePixels *out) {
            return original_pixels(handle,id,revision,out);
        };
        return {image,0,0,source};
    }
    auto &b=entry->buffer;
    if (!b.buffer) return {};
    auto length=cb && r.size?std::min<VkDeviceSize>(r.size,b.range):b.range;
    auto v=game_view({b.buffer,b.offset+dynamicOffset},length,cb?16:r.stride,source);
    return v;
}

struct NewBinding {
    u32 minimum;
    const ef::View *view;
    const VkDescriptorImageInfo *gameImage{};
};
using SetChanges=std::map<u32,std::map<u32,NewBinding>>;

static bool make_set(VkCommandBuffer cmd,const CommandState &s,u32 index,const std::map<u32,NewBinding> &changes,BatchDraw::Set &made) {
    if (index>=s.sets.size()) return false;
    auto &use=s.sets[index];
    auto it=rt->desc.sets.find(use.set);
    if (it==rt->desc.sets.end()) return false;
    auto &set=it->second;
    if (use.offsets.size()!=set.shape->dynamicCount) return false;
    auto &recording=rt->recordings[cmd];
    auto &bank=recording.setPools[set.shape->replica];
    auto &resolved=recording.scratch;
    resolved.clear();
    made.slot=index;made.original=use.set;made.offsets=use.offsets;
    for (auto &[slot,change]:changes) {
        auto b=set.shape->find(slot);
        if (!b || b->descriptorCount!=1) return false;
        auto v=*change.view;
        auto &entry=resolved.emplace_back(slot,b->descriptorType);
        if (b->descriptorType==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || b->descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
            auto donor=set.values.find(b->first);
            if (donor==set.values.end()) return false;
            if (change.gameImage) {
                entry.image=*change.gameImage;
                entry.gameView=v.data->imageViewSerial;
            } else {
                auto texture=rt->kernels.image(v);
                if (!texture) return false;
                entry.image.imageView=texture->sampled(v.viewFormat);
                if (!entry.image.imageView) return false;
                entry.image.imageLayout=VK_IMAGE_LAYOUT_GENERAL;
            }
            entry.image.sampler=b->descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER?donor->second.image.sampler:nullptr;
            continue;
        }
        if (!buffer_type(b->descriptorType)) return false;
        const bool uniform=b->descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
            b->descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        if (uniform && change.minimum && v.size()>change.minimum) v.length=change.minimum;
        const auto bytes=v.size();
        if (!bytes) return false;
        const auto before=rt->metrics.streamBytes;
        auto buffer=snapshot(cmd,v,change.minimum);
        if (!buffer.buffer) return false;
        (uniform?rt->metrics.constantBytes:rt->metrics.storageBytes)+=rt->metrics.streamBytes-before;
        entry.buffer={buffer.buffer,buffer.offset,std::max<size_t>(change.minimum,bytes)};
        if (dynamic(b->descriptorType)) made.offsets[b->dynamicFirst]=0;
    }
    // Offsets belong to the bind command, not the set. Recompute them
    // above even when both the donor and all uploaded ranges are unchanged.
    if (bank.version==set.version && bank.last && bank.replacements==resolved) {
        made.replacement=bank.last;
        ++rt->metrics.setsReused;
        return true;
    }
    if (!bank.remaining) {
        std::map<VkDescriptorType,u32> counts;
        for(auto &b:set.shape->bindings) counts[b.descriptorType]+=b.descriptorCount;
        std::vector<VkDescriptorPoolSize> sizes;
        constexpr u32 page=32;
        for (auto [type,n]:counts) if (n) sizes.push_back({type,n*page});
        VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        ci.maxSets=page;
        ci.poolSizeCount=static_cast<u32>(sizes.size());
        ci.pPoolSizes=sizes.data();
        if (api.CreateDescriptorPool(rt->device,&ci,nullptr,&bank.pool)!=VK_SUCCESS) return false;
        recording.descriptors.push_back(bank.pool);
        recording.pins.push_back(set.shape);
        bank.remaining=page;
    }
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=bank.pool;
    alloc.descriptorSetCount=1;
    alloc.pSetLayouts=&set.shape->replica;
    if (api.AllocateDescriptorSets(rt->device,&alloc,&made.replacement)!=VK_SUCCESS) return false;
    --bank.remaining;
    std::vector<VkCopyDescriptorSet> copies;
    std::vector<VkWriteDescriptorSet> writes;
    copies.reserve(set.shape->bindings.size()-resolved.size());
    writes.reserve(resolved.size());
    auto next=resolved.begin();
    for (auto &b:set.shape->bindings) {
        if (next==resolved.end() || next->binding!=b.binding) {
            VkCopyDescriptorSet copy{VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET};
            copy.srcSet=use.set;copy.dstSet=made.replacement;
            copy.srcBinding=copy.dstBinding=b.binding;
            copy.descriptorCount=b.descriptorCount;
            copies.push_back(copy);
            continue;
        }
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=made.replacement;write.dstBinding=b.binding;write.descriptorCount=1;
        write.descriptorType=b.descriptorType;
        if (next->image.imageView) {
            write.pImageInfo=&next->image;
            if (!next->gameView) recording.pins.push_back(changes.at(b.binding).view->data->texture);
        } else write.pBufferInfo=&next->buffer;
        writes.push_back(write);
        ++next;
    }
    api.UpdateDescriptorSets(rt->device,u32(writes.size()),writes.data(),u32(copies.size()),copies.data());
    bank.last=made.replacement;
    bank.version=set.version;
    bank.replacements.swap(resolved);
    ++rt->metrics.setsBuilt;
    return true;
}
void prepare_fx(VkCommandBuffer cmd,const GraphicsPipeline &layout,const ef::Packet &packet,BatchDraw &draw) {
    auto d=rt->device;
    auto &recording=rt->recordings[cmd];
    std::array<std::shared_ptr<ef::Texture>,2> textures;
    std::array<VkImageView,2> views{};
    const u32 imageCount=packet.glow?1:2;
    for(u32 i=0;i<imageCount;++i) {
        auto &v=packet.glow?packet.glow->texture:packet.slots.get(ef::DrawSlots::PixelViews,60+i);
        // A missing glow map contributes nothing. A missing cutout mask
        // must leave all pixels intact, including when only glow is bound.
        textures[i]=rt->kernels.image(v.data?v:(i?rt->opaque:rt->transparent));
        if (!textures[i] || !(views[i]=textures[i]->sampled(v.viewFormat))) return;
    }
    const auto pipeline=layout.effect(bool(packet.glow),bool(draw.pipeline));
    auto &last=recording.effects;
    if (last.set && last.views==views && (packet.glow ? (!last.params && last.shift==packet.glow->shift) :
        (last.params && !memcmp(last.params->data(),packet.params->data(),sizeof(*packet.params))))) {
        draw.extra=last.set;
        draw.pipeline=pipeline;
        ++rt->metrics.effectsReused;
        return;
    }
    auto &bank=recording.setPools[rt->fxLayout];
    if (!bank.remaining) {
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,32},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,64}};
        VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.maxSets=32;info.poolSizeCount=2;info.pPoolSizes=sizes;
        if (api.CreateDescriptorPool(d,&info,nullptr,&bank.pool)!=VK_SUCCESS) return;
        recording.descriptors.push_back(bank.pool);
        bank.remaining=32;
    }
    VkDescriptorImageInfo images[2]{};
    for(u32 i=0;i<imageCount;++i) {
        recording.pins.push_back(std::move(textures[i]));
        images[i]={nullptr,views[i],VK_IMAGE_LAYOUT_GENERAL};
    }
    const auto params=packet.glow?std::span<const float>(packet.glow->shift):std::span<const float>(*packet.params);
    auto data=stream(cmd,{reinterpret_cast<const unsigned char *>(params.data()),params.size_bytes()});
    if (!data.buffer) return;
    VkDescriptorBufferInfo buffer{data.buffer,data.offset,params.size_bytes()};
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool=bank.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&rt->fxLayout;
    if (api.AllocateDescriptorSets(d,&ai,&draw.extra)!=VK_SUCCESS) return;
    --bank.remaining;
    VkWriteDescriptorSet writes[3]{};
    for(u32 i=0;i<=imageCount;++i) {
        auto &w=writes[i];
        w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet=draw.extra;w.dstBinding=i;w.descriptorCount=1;
        w.descriptorType=i?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if(i) w.pImageInfo=&images[i-1];else w.pBufferInfo=&buffer;
    }
    api.UpdateDescriptorSets(d,1+imageCount,writes,0,nullptr);
    draw.pipeline=pipeline;
    last={packet.params,packet.glow?packet.glow->shift:std::array<float,4>{},views,draw.extra};
    ++rt->metrics.effectsBuilt;
}

bool prepare_sets(VkCommandBuffer cmd,const CommandState &s,const GraphicsPipeline &layout,const ef::DrawSlots &slots,BatchDraw &draw) {
    SetChanges changes;
    for (const auto &[stage,i,v]:slots.bindings) {
        if (!ef::DrawSlots::changed(v,stage,i)) continue;
        const auto &regs=stage==ef::DrawSlots::VertexConstants?layout.vs.cb:
                         stage==ef::DrawSlots::PixelConstants?layout.ps.cb:
                         stage==ef::DrawSlots::VertexViews?layout.vs.t:layout.ps.t;
        if (i>=regs.size()) continue;
        auto &r=regs[i];
        if (!buffer_type(r.type) && !(v.data->image &&
            (r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || r.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER))) continue;
        auto &bindings=changes[r.set];
        if (stage==ef::DrawSlots::PixelConstants) {
            // D3D has independent stage slots. Vulkan can share a single
            // binding between stages. The vertex instance override must
            // survive a later pixel-stage window on that same binding.
            if (auto existing=bindings.find(r.binding);existing!=bindings.end()) {
                existing->second.minimum=std::max(existing->second.minimum,r.size);
                ++rt->metrics.sharedConstants;
                continue;
            }
        }
        const VkDescriptorImageInfo *gameImage=nullptr;
        if (v.original>=0 && v.data->imageViewSerial) {
            // A REF to another game slot retains its exact view (including
            // swizzles), not a newly allocated image of the same dimensions.
            // Only borrow an image still bound by the game for this draw.
            const bool pixel=v.original>=ef::DrawSlots::source_slot(ef::DrawSlots::PixelViews,0);
            const auto &src=pixel?layout.ps.t:layout.vs.t;
            const int slot=v.original-ef::DrawSlots::source_slot(pixel?ef::DrawSlots::PixelViews:ef::DrawSlots::VertexViews,0);
            if (slot<0 || size_t(slot)>=src.size()) continue;
            u32 dynamicOffset=0;
            const auto *entry=descriptor(s,src[slot],dynamicOffset);
            if (!entry) continue;
            auto it=rt->desc.imageViews.find(entry->image.imageView);
            if (it==rt->desc.imageViews.end() || it->second.serial!=v.data->imageViewSerial) continue;
            gameImage=&entry->image;
        }
        bindings[r.binding]={r.size,&v,gameImage};
    }
    if (changes.empty()) return true;
    if (!layout.layout) return false;
    rt->recordings[cmd].pins.push_back(layout.layout);
    for(auto &[index,bindings]:changes)
        if (!make_set(cmd,s,index,bindings,draw.sets.emplace_back())) return false;
    return true;
}
} // namespace ef::vk
