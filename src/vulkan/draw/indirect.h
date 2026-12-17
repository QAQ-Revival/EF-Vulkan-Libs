#pragma once
#include "vulkan/resources/inline_bytes.h"
#include <algorithm>
#include <bitset>
#include <cstring>

namespace ef::vk {
// A staging map can change before submission. Only resolve arguments
// whose bytes originate in immutable commands from this recording.
template<class Draw>
struct IndirectList {
    std::shared_ptr<const ef::Bytes> bytes;
    size_t offset{};
    u32 count{},stride{};
    std::bitset<256> opaque;
    bool omitOpaque{};
    bool preserved(u32 i) const {return i<opaque.size() && opaque[i];}

    bool load(std::span<const IndexWrite> writes,const Region &buffer,Bound range,u32 draws,u32 step,
              bool allowMixed=false) {
        opaque.reset();
        omitOpaque=false;
        if (!draws || (draws>1 && (step<sizeof(Draw) || step%4))) return false;
        const auto length=VkDeviceSize(draws-1)*step+sizeof(Draw);
        auto p=read(writes,buffer,range,length);
        // Padding between commands is not consumed by Vulkan. Repack a
        // bounded number of independently written commands when it is unknown.
        if (!p.data) {
            if (draws<2 || (!allowMixed && step==sizeof(Draw)) || draws>opaque.size() ||
                !buffer.indirect || buffer.gpuWritable || writes.empty() || writes.size()>32768/draws ||
                range.offset>buffer.size || length>buffer.size-range.offset) return false;
            auto packed=std::make_shared<Bytes>(draws*sizeof(Draw));
            for (u32 i=0;i<draws;++i) {
                auto item=read(writes,buffer,{range.buffer,range.offset+VkDeviceSize(i)*step},sizeof(Draw));
                if (!item.data) {
                    if (!allowMixed) return false;
                    // The caller will replay this range as an indirect draw
                    // from its original buffer. Never interpret the padding.
                    opaque.set(i);
                    continue;
                }
                std::memcpy(packed->data()+i*sizeof(Draw),item.data->data()+item.offset,sizeof(Draw));
            }
            if (opaque.count()==draws) return false;
            p={std::move(packed),0,true};
            step=sizeof(Draw);
        }
        bytes=std::move(p.data);
        offset=p.offset;
        count=draws;
        stride=step;
        return true;
    }
    static bool read_count(std::span<const IndexWrite> writes,const Region &buffer,Bound range,u32 &maximum) {
        auto p=read(writes,buffer,range,sizeof(u32));
        if (!p.data) return false;
        u32 count{};
        std::memcpy(&count,p.data->data()+p.offset,sizeof(count));
        maximum=std::min(count,maximum);
        return true;
    }
    Draw operator[](u32 i) const {
        Draw draw{};
        std::memcpy(&draw,bytes->data()+offset+size_t(i)*stride,sizeof(draw));
        return draw;
    }
private:
    static InlineBytes read(std::span<const IndexWrite> writes,const Region &buffer,
                            Bound range,VkDeviceSize length) {
        if (!buffer.indirect || buffer.gpuWritable || range.offset%4 ||
            range.offset>buffer.size || length>buffer.size-range.offset) return {};
        return inline_bytes(writes,range,buffer.serial,length);
    }
};
using IndirectDraws=IndirectList<VkDrawIndexedIndirectCommand>;
using VertexIndirectDraws=IndirectList<VkDrawIndirectCommand>;
} // namespace ef::vk
