static ef::View binding_view(const State &s,const Layout &layout,std::string_view name) {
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
        image->width=meta->second.width;image->height=meta->second.height;image->image=true;
        image->format="dxgi"+std::to_string(vi->second.format?vi->second.format:meta->second.format);
        image->mips=meta->second.mips;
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

static bool make_set(VkCommandBuffer cmd,const State &s,u32 index,const std::map<u32,NewBinding> &changes,BatchDraw::Set &made) {
    if (index>=s.sets.size()) return false;
    auto &use=s.sets[index];
    auto it=rt->desc.sets.find(use.set);
    if (it==rt->desc.sets.end()) return false;
    auto &set=it->second;
    if (use.offsets.size()!=set.shape->dynamicCount) return false;
    std::map<VkDescriptorType,u32> counts;
    for(auto &b:set.shape->bindings) counts[b.descriptorType]+=b.descriptorCount;
    auto &recording=rt->recordings[cmd];
    auto &bank=recording.setPools[set.shape->replica];
    if (!bank.remaining) {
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
    made.slot=index;made.original=use.set;made.offsets=use.offsets;
    if (api.AllocateDescriptorSets(rt->device,&alloc,&made.replacement)!=VK_SUCCESS) return false;
    --bank.remaining;
    std::vector<VkCopyDescriptorSet> copies;
    std::vector<VkWriteDescriptorSet> writes;
    std::vector<VkDescriptorBufferInfo> buffers;
    std::vector<VkDescriptorImageInfo> images;
    images.reserve(changes.size());
    buffers.reserve(changes.size());
    size_t dyn=0;
    for(auto &b:set.shape->bindings) {
        const auto change=changes.find(b.binding);
        if (change==changes.end()) {
            VkCopyDescriptorSet copy{VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET};
            copy.srcSet=use.set;copy.dstSet=made.replacement;
            copy.srcBinding=copy.dstBinding=b.binding;
            copy.descriptorCount=b.descriptorCount;
            if (copy.descriptorCount) copies.push_back(copy);
        } else {
            if (b.descriptorCount!=1) return false;
            auto v=*change->second.view;
            if (b.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || b.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
                auto donor=set.values.find({b.binding,0});
                if (donor==set.values.end()) return false;
                VkDescriptorImageInfo image{};
                if (change->second.gameImage) image=*change->second.gameImage;
                else {
                    auto texture=rt->kernels.image(v);
                    if (!texture) return false;
                    image.imageView=texture->sampled(v.viewFormat);
                    if (!image.imageView) return false;
                    image.imageLayout=VK_IMAGE_LAYOUT_GENERAL;
                    recording.pins.push_back(texture);
                }
                image.sampler=donor->second.image.sampler;
                images.push_back(image);
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet=made.replacement;write.dstBinding=b.binding;write.descriptorCount=1;
                write.descriptorType=b.descriptorType;write.pImageInfo=&images.back();
                writes.push_back(write);
                continue;
            }
            if (!buffer_type(b.descriptorType)) return false;
            const auto minimum=change->second.minimum;
            if (minimum && (b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
                b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) && v.size()>minimum) v.length=minimum;
            const auto bytes=v.size();
            if (!bytes) return false;
            const auto before=rt->streamBytes;
            auto buffer=snapshot(cmd,v,minimum);
            if (!buffer.buffer) return false;
            auto &bytesWritten=(b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
                b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC)?rt->constantBytes:rt->storageBytes;
            bytesWritten+=rt->streamBytes-before;
            buffers.push_back({buffer.buffer,buffer.offset,std::max<size_t>(minimum,bytes)});
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet=made.replacement; write.dstBinding=b.binding;write.descriptorCount=1;
            write.descriptorType=b.descriptorType;write.pBufferInfo=&buffers.back();
            writes.push_back(write);
            if (dynamic(b.descriptorType)) made.offsets[dyn]=0;
        }
        if (dynamic(b.descriptorType)) dyn+=b.descriptorCount;
    }
    if (writes.size()!=changes.size()) return false;
    api.UpdateDescriptorSets(rt->device,u32(writes.size()),writes.data(),u32(copies.size()),copies.data());
    return true;
}
static void prepare_fx(VkCommandBuffer cmd,const Layout &layout,const ef::Packet &packet,BatchDraw &draw) {
    auto d=rt->device;
    auto &recording=rt->recordings[cmd];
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
    for(u32 i=0;i<2;++i) {
        auto &v=packet.slots.get(ef::DrawSlots::PixelViews,60+i);
        // A missing glow map contributes nothing. A missing cutout mask
        // must leave all pixels intact, including when only glow is bound.
        auto texture=rt->kernels.image(v.data?v:(i?rt->opaque:rt->transparent));
        if (!texture) return;
        recording.pins.push_back(texture);
        auto sampled=texture->sampled(v.viewFormat);
        if (!sampled) return;
        images[i]={nullptr,sampled,VK_IMAGE_LAYOUT_GENERAL};
    }
    auto data=stream(cmd,{reinterpret_cast<const unsigned char *>(packet.params->data()),sizeof(*packet.params)});
    if (!data.buffer) return;
    VkDescriptorBufferInfo buffer{data.buffer,data.offset,sizeof(*packet.params)};
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool=bank.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&rt->fxLayout;
    if (api.AllocateDescriptorSets(d,&ai,&draw.extra)!=VK_SUCCESS) return;
    --bank.remaining;
    VkWriteDescriptorSet writes[3]{};
    for(u32 i=0;i<3;++i) {
        auto &w=writes[i];
        w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet=draw.extra;w.dstBinding=i;w.descriptorCount=1;
        w.descriptorType=i?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if(i) w.pImageInfo=&images[i-1];else w.pBufferInfo=&buffer;
    }
    api.UpdateDescriptorSets(d,3,writes,0,nullptr);
    draw.pipeline=draw.pipeline?layout.wideFx:layout.fx;
}

static bool prepare_sets(VkCommandBuffer cmd,const State &s,const Layout &layout,const ef::DrawSlots &slots,BatchDraw &draw) {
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
                ++rt->sharedConstants;
                continue;
            }
        }
        const VkDescriptorImageInfo *gameImage=nullptr;
        if (v.data->imageViewSerial) {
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
