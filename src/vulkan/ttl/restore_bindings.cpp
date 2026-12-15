#include "restore.h"

namespace ef::ttl {
namespace {
bool range(const LiveBindings &live,vk::Bound b,std::uint64_t serial,VkDeviceSize n,bool index=false) {
    auto it=live.buffers.find(b.buffer);
    if (!b.buffer || !serial || !n || it==live.buffers.end()) return false;
    auto &region=it->second;
    return region.serial==serial && region.memory && (!index || region.index) && b.offset<region.size &&
           (n==VK_WHOLE_SIZE || n<=region.size-b.offset);
}
}

bool Restore::geometry(const LiveBindings &live,const vk::CommandState &s) const noexcept {
    if (s.ib.buffer!=ib.buffer || s.ib.offset!=ib.offset || s.type!=type || s.indexSize!=indexSize ||
        s.restore.index!=trace.index || s.restore.index2!=trace.index2 || s.restore.strides!=trace.strides)
        return false;
    const auto width=type==VK_INDEX_TYPE_UINT16?2u:type==VK_INDEX_TYPE_UINT32?4u:0u;
    if (!width || ib.offset%width || (indexSize!=VK_WHOLE_SIZE && indexSize%width) ||
        (trace.index2 && (!index2 || index2!=s.bindIndex2 || !indexSize)) ||
        (!trace.index2 && indexSize) ||
        !range(live,ib,trace.index,indexSize?indexSize:VK_WHOLE_SIZE,true)) return false;
    if (fixed.stride?(fixed.vertices&~trace.strides)!=0:trace.strides!=0) return false;
    for (u32 i=0;i<vb.size();++i) if (touched&(1u<<i)) {
        const bool stride=(trace.strides&(1u<<i))!=0;
        if (s.restore.vertices[i]!=trace.vertices[i] || s.vb[i].buffer!=vb[i].buffer ||
            s.vb[i].offset!=vb[i].offset || s.sized[i]!=sized[i] ||
            (sized[i] && s.sizes[i]!=sizes[i]) ||
            ((sized[i] || stride) && (!vertices2 || vertices2!=s.bindVertices2)) ||
            (stride && (!s.dynamicStride[i] || s.strides[i]!=strides[i] || !strides[i])) ||
            !range(live,vb[i],trace.vertices[i],sized[i]?sizes[i]:VK_WHOLE_SIZE)) return false;
    }
    return true;
}

bool Restore::descriptors(const LiveBindings &live,const vk::CommandState &s) const noexcept {
    if (!count || count>sets.size()) return false;
    for (u32 i=0;i<sets.size();++i) {
        const auto &binding=sets[i];
        if (i>=count) {
            // A higher set from a different layout could be disturbed by set 0.
            if (binding.set || s.sets[i].set || trace.versions[i]) return false;
            continue;
        }
        if (!binding.set || s.sets[i].set!=binding.set || s.sets[i].offsets!=binding.offsets ||
            !trace.versions[i] || s.restore.versions[i]!=trace.versions[i]) return false;
        auto it=live.descriptors.sets.find(binding.set);
        if (it==live.descriptors.sets.end()) return false;
        const auto &set=it->second;
        if (set.version!=trace.versions[i] || !set.pool || !set.replayComplete ||
            !set.shape || set.shape!=layout->replayShapes[i] || !set.shape->replayBindings ||
            set.shape->device!=layout->d || set.shape->dynamicCount!=binding.offsets.size()) return false;
        u32 pos=0;
        for (const auto &desc:set.shape->bindings) {
            if (!vk::dynamic(desc.descriptorType)) continue;
            const auto align=desc.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC?
                live.uniformAlignment:live.storageAlignment;
            if (!align || desc.dynamicFirst!=pos || desc.descriptorCount>binding.offsets.size()-pos) return false;
            for (u32 j=0;j<desc.descriptorCount;++j) {
                auto value=set.values.find(desc.first+j);
                if (value==set.values.end()) return false;
                const auto &info=value->second.buffer;
                const auto offset=binding.offsets[pos++];
                if (offset%align || info.offset%align || info.offset>VK_WHOLE_SIZE-offset ||
                    (info.range==VK_WHOLE_SIZE && offset) ||
                    !range(live,{info.buffer,info.offset+offset},value->second.bufferStamp,info.range)) return false;
            }
        }
        if (pos!=binding.offsets.size()) return false;
    }
    return true;
}
}
