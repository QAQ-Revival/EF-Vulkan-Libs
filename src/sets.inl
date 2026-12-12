static ef::View binding_view(const State &s,const Layout &layout,std::string_view name) {
    const bool vs=name.starts_with("vs-");
    const auto &stage=vs?layout.vs:layout.ps;
    const bool cb=name.starts_with("vs-cb") || name.starts_with("ps-cb");
    const auto &regs=cb?stage.cb:stage.t;
    int i=slot_of(name,cb?(vs?"vs-cb":"ps-cb"):(vs?"vs-t":"ps-t"));
    if (i<0 || size_t(i)>=regs.size()) return {};
    auto &r=regs[i];
    u32 dynamicOffset=0;
    auto *entry=descriptor(s,r,dynamicOffset);
    if (!entry) return {};
    auto &b=entry->buffer;
    if (!b.buffer) return {};
    auto length=cb && r.size?std::min<VkDeviceSize>(r.size,b.range):b.range;
    auto v=game_view({b.buffer,b.offset+dynamicOffset},length,cb?16:r.stride,
        (cb?32:64)+(vs?0:128)+i);
    return v;
}

struct NewBinding {
    const ef::Register *slot;
    const ef::View *view;
};
using SetChanges=std::map<u32,std::map<u32,NewBinding>>;

static bool change_buffers(const std::vector<ef::Register> &regs, const auto &views,SetChanges &changes) {
    for(size_t i=0;i<views.size() && i<regs.size();++i) {
        const auto &v=views[i];
        if (!v.data || (v.original>=0 && !v.offset)) continue;
        auto &r=regs[i];
        if (!buffer_type(r.type)) continue;
        changes[r.set][r.binding]={&r,&v};
    }
    return true;
}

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
            if (b.descriptorCount!=1 || !buffer_type(b.descriptorType)) return false;
            auto &v=*change->second.view;
            auto data=v.read();
            if (data.empty()) return false;
            const auto minimum=change->second.slot->size;
            auto buffer=stream(cmd,data,minimum);
            if (!buffer.buffer) return false;
            buffers.push_back({buffer.buffer,buffer.offset,std::max<size_t>(minimum,data.size())});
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
static bool prepare_sets(VkCommandBuffer cmd,const State &s,const Layout &layout,const ef::Slots &slots,BatchDraw &draw) {
    SetChanges changes;
    change_buffers(layout.vs.cb,slots.vsCB,changes);
    change_buffers(layout.ps.cb,slots.psCB,changes);
    change_buffers(layout.vs.t,slots.vs,changes);
    change_buffers(layout.ps.t,slots.ps,changes);
    if (changes.empty()) return true;
    if (!layout.layout) return false;
    rt->recordings[cmd].pins.push_back(layout.layout);
    for(auto &[index,bindings]:changes)
        if (!make_set(cmd,s,index,bindings,draw.sets.emplace_back())) return false;
    return true;
}
