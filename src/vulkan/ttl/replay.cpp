#include "replay.h"
#include <algorithm>
#include <cmath>

namespace ef::ttl {
std::weak_ptr<const Replay> Replay::freeze(vk::Recording &recording,const vk::GraphicsPipeline &g,
    const vk::CommandState &s,const vk::BatchDraw &b,
    std::shared_ptr<const ReplayPipeline> verified,const ReplayResources &resources,
    std::shared_ptr<LayerFrame> frame,CaptureDraw opacity) {
    if (!verified || !verified->matches(g,s,b) || !resources.cmd || !resources.pool ||
        !resources.poolOwner || !resources.uniformAlignment || !frame || !frame->compatible() ||
        frame->reserve(0)!=VK_SUCCESS ||
        !b.instances || !b.draw.count || b.maxVertex<0 || b.start>UINT32_MAX-(b.instances-1)) return {};
    auto input=ReplayInput::from(g.recipe->snapshot,g,s,b);
    if (!input || *input!=verified->input || input->extent.width!=resources.screen.width ||
        input->extent.height!=resources.screen.height) return {};
    auto replay=std::make_shared<Replay>();
    replay->cmd=resources.cmd;replay->pool=resources.pool;
    replay->owners.push_back(resources.poolOwner);
    replay->frame=std::move(frame);replay->pipeline=std::move(verified);
    replay->draw=opacity;
    auto &draw=replay->draw;
    draw.count=b.draw.count;draw.first=b.draw.first;draw.base=b.draw.base;
    draw.instances=b.instances;draw.start=b.start;draw.flipViewport=input->flip;draw.litExtras=b.extra;
    if (!replay->collect(g,s,b,resources)) return {};
    replay->pinIndex=recording.pins.size();
    recording.pins.push_back(replay);
    return replay;
}

bool Replay::collect(const vk::GraphicsPipeline &g,const vk::CommandState &s,const vk::BatchDraw &b,
                     const ReplayResources &r) {
    auto hold=[&](const Pin &owner) {
        if (!owner) return false;
        if (std::none_of(owners.begin(),owners.end(),[&](const auto &held) {
            return !held.owner_before(owner) && !owner.owner_before(held);
        })) owners.push_back(owner);
        return true;
    };
    auto buffer=[&](VkBuffer key,VkDeviceSize offset,VkDeviceSize bytes) {
        auto it=r.buffers.find(key);
        return key && it!=r.buffers.end() && offset<=it->second.bytes &&
               bytes && bytes<=it->second.bytes-offset && hold(it->second.owner);
    };
    auto uniform=[&](VkDescriptorBufferInfo info,u32 dynamic) {
        return info.offset%r.uniformAlignment==0 && dynamic%r.uniformAlignment==0 &&
               info.offset<=VK_WHOLE_SIZE-dynamic && buffer(info.buffer,info.offset+dynamic,info.range);
    };
    auto sampled=[&](Sample src) {
        auto it=r.images.find(src.view);
        return src.view && it!=r.images.end() && (src.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
               src.layout==VK_IMAGE_LAYOUT_GENERAL) && hold(it->second);
    };
    if (!uniform(draw.params,0) || draw.params.range<sizeof(MaskParams) ||
        !sampled(draw.mask) || !sampled(draw.cutout)) return false;
    const auto mask=r.opacity.find({draw.params.buffer,draw.params.offset});
    if (mask==r.opacity.end()) return false;
    const auto &params=mask->second;
    const bool cutout=pipeline->mode==FragmentMode::Cutout || pipeline->mode==FragmentMode::MaskedGlow;
    if (!std::isfinite(params.alpha) || params.channel>3 || params.invert>1 || params.flags>3 ||
        bool(params.flags&MaskParams::cutout)!=cutout) return false;
    ib=b.ib.buffer?b.ib:s.ib;
    indexType=b.ib.buffer?b.type:s.type;
    const auto width=indexType==VK_INDEX_TYPE_UINT32?4u:indexType==VK_INDEX_TYPE_UINT16?2u:0u;
    const auto end=(VkDeviceSize(draw.first)+draw.count)*width;
    if (!width || ib.offset%width || !buffer(ib.buffer,ib.offset,end) ||
        (!b.ib.buffer && s.indexSize && end>s.indexSize)) return false;
    for (const auto &v:pipeline->input.bindings) {
        const auto i=v.binding;
        auto source=b.vb[i].buffer?b.vb[i]:s.vb[i];
        const auto vertices=VkDeviceSize(b.maxVertex)+1;
        if (vertices>VK_WHOLE_SIZE/v.stride || !buffer(source.buffer,source.offset,vertices*v.stride) ||
            (!b.vb[i].buffer && s.sized[i] && vertices*v.stride>s.sizes[i])) return false;
        streams.push_back({i,source});
    }
    const u32 base=g.layout->extras;
    sets.assign(s.sets.begin(),s.sets.begin()+base);
    std::array<bool,8> replaced{};
    for (const auto &edit:b.sets) {
        if (edit.slot>=base || replaced[edit.slot] || !edit.original || edit.original!=s.sets[edit.slot].set ||
            !edit.replacement || edit.offsets.size()!=s.sets[edit.slot].offsets.size()) return false;
        sets[edit.slot]={edit.replacement,edit.offsets};
        replaced[edit.slot]=true;
    }
    // Only frozen sets with a known layout, contents and owner may survive
    // the end of the source pass. Offsets describe the effective set.
    auto check=[&](u32 slot,VkDescriptorSet set,std::span<const u32> offsets) {
        auto it=r.sets.find(set);
        if (!set || it==r.sets.end() || it->second.slot!=slot ||
            it->second.layout!=g.layout->extended || !hold(it->second.owner)) return false;
        size_t index=0;
        const auto &bindings=it->second.bindings;
        for (const auto &[_,entry]:bindings) {
            if (entry.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) {
                if (index>=offsets.size() || !uniform(entry.buffer,offsets[index++])) return false;
            } else if (entry.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
                if (!uniform(entry.buffer,0)) return false;
            } else if (entry.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) {
                if (!sampled(entry.image)) return false;
            } else return false;
        }
        if (index!=offsets.size()) return false;
        if (slot<base) return true;
        if (pipeline->mode!=FragmentMode::Cutout) {
            if (!bindings.contains(0) || bindings.at(0).type!=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
                bindings.at(0).buffer.range<16 || !bindings.contains(1) ||
                bindings.at(1).type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) return false;
        }
        if (pipeline->mode==FragmentMode::Glow) return true;
        return bindings.contains(2) && bindings.at(2).type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE &&
            bindings.at(2).image.view==draw.cutout.view && bindings.at(2).image.layout==draw.cutout.layout;
    };
    for (u32 i=0;i<base;++i) if (!check(i,sets[i].set,sets[i].offsets)) return false;
    for (auto io:{&g.vs,&g.ps}) for (auto &reg:io->bindings) {
        if (reg.set>=base || reg.descriptors!=1) return false;
        auto &bindings=r.sets.at(sets[reg.set].set).bindings;
        auto it=bindings.find(reg.binding);
        if (it==bindings.end()) return false;
        const auto &v=it->second;
        if (reg.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
            if ((v.type!=reg.type && v.type!=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) || v.buffer.range<reg.size) return false;
        } else if (reg.type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || v.type!=reg.type || !reg.sampled2D || reg.uintImage) return false;
    }
    return !draw.litExtras || check(base,draw.litExtras,{});
}

VkResult Replay::record(VkCommandBuffer command,const vk::Recording &recording,const vk::Loader &api) const {
    if (cmd!=command || pinIndex>=recording.pins.size() || recording.pins[pinIndex].get()!=this ||
        frame->reserve(0)!=VK_SUCCESS ||
        !api.CmdBindDescriptorSets || !api.CmdBindVertexBuffers || !api.CmdBindIndexBuffer)
        return VK_ERROR_INITIALIZATION_FAILED;
    for (u32 i=0;i<sets.size();++i) {
        const auto &s=sets[i];
        api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline->layout->extended,
                                  i,1,&s.set,u32(s.offsets.size()),s.offsets.data());
    }
    for (const auto &v:streams) api.CmdBindVertexBuffers(cmd,v.slot,1,&v.data.buffer,&v.data.offset);
    api.CmdBindIndexBuffer(cmd,ib.buffer,ib.offset,indexType);
    return frame->record(*pipeline->capture,cmd,pool,draw);
}
}
