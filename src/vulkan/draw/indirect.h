#pragma once
#include "vulkan/resources/index_tracking.h"
#include <algorithm>
#include <cstring>

namespace ef::vk {
// A staging map can change any time before queue submission. Only a full
// inline update in this recording gives us immutable command arguments.
struct IndirectDraws {
    using Draw=VkDrawIndexedIndirectCommand;
    std::shared_ptr<const ef::Bytes> bytes;
    size_t offset{};
    u32 count{},stride{};

    bool load(std::span<const IndexWrite> writes,const Region &buffer,Bound range,u32 draws,u32 step) {
        if (!draws || (draws>1 && (step<sizeof(Draw) || step%4))) return false;
        const auto length=VkDeviceSize(draws-1)*step+sizeof(Draw);
        auto p=last_update(writes,buffer,range,length);
        if (!p) return false;
        bytes=p->data;
        offset=range.offset-p->offset;
        count=draws;
        stride=step;
        return true;
    }
    static bool read_count(std::span<const IndexWrite> writes,const Region &buffer,Bound range,u32 &maximum) {
        auto p=last_update(writes,buffer,range,sizeof(u32));
        if (!p) return false;
        u32 count{};
        std::memcpy(&count,p->data->data()+(range.offset-p->offset),sizeof(count));
        maximum=std::min(count,maximum);
        return true;
    }
    Draw operator[](u32 i) const {
        Draw draw{};
        std::memcpy(&draw,bytes->data()+offset+size_t(i)*stride,sizeof(draw));
        return draw;
    }
private:
    static const IndexWrite *last_update(std::span<const IndexWrite> writes,const Region &buffer,
                                         Bound range,VkDeviceSize length) {
        if (!buffer.indirect || buffer.gpuWritable || range.offset%4 ||
            range.offset>buffer.size || length>buffer.size-range.offset) return nullptr;
        for (auto it=writes.rbegin();it!=writes.rend();++it) {
            if (it->dst!=range.buffer || it->serial!=buffer.serial || it->offset>=range.offset+length) continue;
            if (it->offset<=range.offset && range.offset-it->offset>=it->length) continue;
            if (it->offset>range.offset || it->kind!=IndexWrite::Update || !it->data ||
                it->length!=it->data->size() || length>it->length-(range.offset-it->offset)) return nullptr;
            return &*it;
        }
        return nullptr;
    }
};
} // namespace ef::vk
