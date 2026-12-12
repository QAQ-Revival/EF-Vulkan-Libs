#pragma once
#include "script.h"
#include <map>
#include <tuple>

namespace ef {
// Temporary A/B diagnostic. Never suppress a replacement or a colour
// draw. An original pass is eligible only while that same indexed region
// has recent evidence of an actual visible mesh replacement.
class DepthProbe {
    using Region=std::tuple<u32,u32,u32>;
    struct History {
        u32 visible{},last{},seen{},dropped{};
        uint64_t mask{};
    };
    std::map<Region,History> regions;
    static Region key(const Input &in) {return {in.hash,in.first,in.count};}
public:
    bool held{};
    u32 suppressed{};
    void visible(u32 frame,const Input &in,const Output &out) {
        if (!in.outputs || !out.skip || out.failed) return;
        for (const auto &packet:out.draws) {
            const auto &s=packet.slots;
            if (s.ib.data && s.ib.original<0 && s.vb[0].data && s.vb[0].original<0) {
                regions[key(in)].visible=frame;
                break;
            }
        }
    }
    bool omit(u32 frame,const Input &in,const Output &out) {
        if (in.outputs || in.instances!=1 || !out.skip || out.failed || out.draws.size()!=1) return false;
        const auto &p=out.draws.front();
        if (p.slots.wideBlend || (p.slots.ib.data && p.slots.ib.original<0) ||
            p.draw.count!=in.count || p.draw.first!=in.first || p.draw.base!=in.base ||
            p.instances!=in.instances || p.start!=in.start) return false;
        for (const auto &v:p.slots.vb) if (v.data && v.original<0) return false;
        auto it=regions.find(key(in));
        if (it==regions.end() || frame-it->second.visible>2) return false;
        auto &h=it->second;
        const auto delta=frame-h.last;
        h.mask=(delta>=64?0:h.mask<<delta)|1;
        h.last=frame;++h.seen;
        if (!held) return false;
        ++h.dropped;++suppressed;
        return true;
    }
    void report(u32 frame,auto write) {
        for (auto &[region,h]:regions) if (h.seen) {
            write(region,h.last,h.mask,h.seen,h.dropped);
            h.seen=h.dropped=0;
        }
        std::erase_if(regions,[frame](const auto &entry){return frame-entry.second.visible>2;});
    }
};
}
