#pragma once
#include "script.h"
#include <algorithm>
#include <cstring>

namespace ef {
// Compare replacement data at the same mesh indices across depth and
// colour passes. Only inspect CPU snapshots that are already resident.
// Hash the referenced matrices, not unrelated bones imported later.
struct PoseSample {
    u32 config{},positions{},history{},blend{},current{},previous{};
    u32 configs{},vertices{},oldVertices{},matrices{},oldMatrices{};
    static std::span<const unsigned char> resident(const View &v) {
        if (!v.data || v.data->mapped || !v.data->bytes || v.original>=0) return {};
        return v.read();
    }
    void add(const Packet &p,u32 configSlot,u32 blendOffset) {
        const auto &s=p.slots;
        const auto cb=resident(s.get(DrawSlots::VertexConstants,configSlot));
        u32 base[2]{};
        if (cb.size()>=InstanceWindow::size) {
            ++configs;
            config=crc32c(cb.data(),InstanceWindow::size,config);
            std::memcpy(base,cb.data()+5*16,sizeof(base));
        }
        const auto ib=resident(s.ib);
        if (ib.empty() || !p.draw.count) return;
        const auto width=s.ib.data->format=="r16_uint"?2u:s.ib.data->format=="r32_uint"?4u:s.ib.data->stride;
        if ((width!=2 && width!=4) || uint64_t(p.draw.first)+p.draw.count>ib.size()/width) return;
        const auto pos=resident(s.vb[0]),old=resident(s.vb[3]),weights=resident(s.vb[2]);
        const auto skeleton=resident(s.get(DrawSlots::VertexViews,0));
        const auto stride=weights.empty()?0:s.vb[2].data->stride;
        const auto n=std::min(24u,p.draw.count);
        for (u32 i=0;i<n;++i) {
            const auto at=p.draw.first+uint64_t(i)*p.draw.count/n;
            u32 index=0;
            std::memcpy(&index,ib.data()+at*width,width);
            const auto vertex=int64_t(index)+p.draw.base;
            if (vertex<0) continue;
            auto position=[&](const auto &bytes,const View &v,u32 &hash,u32 &count) {
                if (bytes.empty() || v.data->stride<12 || size_t(vertex)>=bytes.size()/v.data->stride) return;
                hash=crc32c(bytes.data()+vertex*v.data->stride,12,hash);
                ++count;
            };
            position(pos,s.vb[0],positions,vertices);
            position(old,s.vb[3],history,oldVertices);
            if (!s.wideBlend || uint64_t(blendOffset)+8>stride || size_t(vertex)>=weights.size()/stride) continue;
            auto record=weights.data()+vertex*stride;
            blend=crc32c(record,stride,blend);
            uint16_t bones[4];
            std::memcpy(bones,record+blendOffset,sizeof(bones));
            auto append=[&](u32 start,u32 &hash,u32 &count) {
                if (start<1536) return;
                for (auto bone:bones) {
                    const uint64_t offset=(uint64_t(start)+3+3*bone)*16;
                    if (offset+48>skeleton.size()) continue;
                    hash=crc32c(skeleton.data()+offset,48,hash);
                    ++count;
                }
            };
            append(base[0],current,matrices);
            append(base[1],previous,oldMatrices);
        }
    }
};
}
