#include "inline_bytes.h"
#include <algorithm>
#include <cstring>

namespace ef::vk {
namespace {
using Writes=std::span<const IndexWrite>;
bool overlaps(const IndexWrite &w,Bound b,uint64_t serial,VkDeviceSize size) {
    if (w.dst!=b.buffer || w.serial!=serial || !w.length) return false;
    return w.offset<=b.offset?b.offset-w.offset<w.length:w.offset-b.offset<size;
}

// Resolve newest overlapping writes first. A copy reads the state at the
// copy, never a later update to its source or an unsubmitted staging map.
struct Reader {
    size_t remaining=16384;
    bool read(Writes writes,Bound b,uint64_t serial,std::span<unsigned char> out,unsigned depth=0) {
        if (depth>=48 || !serial || !b.buffer || out.size()>UINT64_MAX-b.offset) return false;
        while (!writes.empty()) {
            if (!remaining) return false;
            --remaining;
            const auto &w=writes.back();
            writes=writes.first(writes.size()-1);
            if (!overlaps(w,b,serial,out.size())) continue;
            const auto begin=std::max(w.offset,b.offset);
            const size_t head=size_t(begin-b.offset);
            const auto skip=begin-w.offset;
            const size_t count=size_t(std::min<VkDeviceSize>(out.size()-head,w.length-skip));
            auto middle=out.subspan(head,count);
            switch (w.kind) {
            case IndexWrite::Update:
                if (!w.data || w.data->size()!=w.length) return false;
                std::memcpy(middle.data(),w.data->data()+skip,count);
                break;
            case IndexWrite::Fill:
                if (w.offset%4 || w.length%4) return false;
                for (size_t j=0;j<count;++j)
                    middle[j]=static_cast<unsigned char>(w.pattern>>(((skip+j)&3)*8));
                break;
            case IndexWrite::Copy:
                if (w.opaqueSource || skip>UINT64_MAX-w.sourceOffset ||
                    !read(writes,{w.src,w.sourceOffset+skip},w.sourceSerial,middle,depth+1)) return false;
                break;
            default:return false;
            }
            if (head && !read(writes,b,serial,out.first(head),depth+1)) return false;
            if (head+count==out.size()) return true;
            return read(writes,{b.buffer,begin+count},serial,out.subspan(head+count),depth+1);
        }
        return false;
    }
};
}

InlineBytes inline_bytes(Writes writes,Bound b,uint64_t serial,VkDeviceSize size) {
    const InlineBytes unknown{nullptr,0,true};
    if (!b.buffer || !serial || !size || size>UINT64_MAX-b.offset) return unknown;
    for (size_t i=writes.size();i;--i) {
        const auto &w=writes[i-1];
        if (!overlaps(w,b,serial,size)) continue;
        if (w.kind==IndexWrite::Invalidate) return unknown;
        if (w.kind==IndexWrite::Update && w.offset<=b.offset && size<=w.length-(b.offset-w.offset)) {
            if (!w.data || w.length!=w.data->size()) return unknown;
            return {w.data,size_t(b.offset-w.offset),true};
        }
        // Bound reconstruction cost, especially for whole-buffer fills.
        if (size>(1u<<20) || (w.kind==IndexWrite::Copy && (!w.sourceSerial || w.opaqueSource))) return unknown;
        auto data=std::make_shared<Bytes>(size_t(size));
        if (!Reader{}.read(writes.first(i),b,serial,*data)) return unknown;
        return {std::move(data),0,true};
    }
    return {};
}
}
