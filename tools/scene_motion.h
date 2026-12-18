#pragma once
#include "scene_inputs.h"
#include "material_report.h"
#include <array>
#include <cstring>
#include <cstdlib>

namespace ef::audit {
// Deterministic motion uses the same selector list as a steady run.
// A record's position and both matrix bases follow it when the order changes.
struct MotionStep {
    u32 tick;
    bool paired() const {return tick%48<32;}
    bool reverse() const {return (tick/3)%2!=0;}
    bool present(u32 group) const {
        // Periodically miss more than one frame, then reacquire the actor.
        return (tick+group*7)%96<92;
    }
    static float wave(u32 t) {
        return float(16-std::abs(int(t%64)-32))/64.f;
    }
    void animate(const SceneInput &source,u32 group) const {
        auto cb=source.constants.write();
        auto bones=source.matrices.write();
        for (u32 i=0;i<(paired()?2u:1u);++i) {
            const u32 who=reverse() && paired()?1-i:i;
            const auto phase=tick+group*7+who*16;
            const float root[]={float(group*16+who*4+1)+wave(phase),1.f,2.f+wave(phase+16)};
            std::memcpy(cb.data()+i*InstanceWindow::size+48,root,sizeof(root));
            for (u32 side=0;side<2;++side) {
                const u32 base=(side?4096:1536)+who*6144;
                const float translation=float(who)/4.f+wave(phase+64-side);
                for (u32 row=3;row<2400;row+=3)
                    std::memcpy(bones.data()+16*(base+row)+12,&translation,sizeof(translation));
            }
        }
    }
};

struct MotionReport {
    struct Pass {
        u32 outputs,width,height;
        uint64_t inputs{},original{},hidden{},packets{},configs{},current{},history{};
    };
    std::array<Pass,4> passes{{{0,0,0},{31,2048,2048},{1,1920,1080},{3,3840,2160}}};
    u32 pairs{},reversals{},departures{};
    std::vector<SceneInput> posed;

    void prepare(u32 groups) {
        // Keep the warm-up scene untouched for the second reload round.
        posed.reserve(groups*2);
        for (u32 i=0;i<groups;++i) {
            posed.emplace_back(i,false);
            posed.emplace_back(i,true);
        }
    }
    const SceneInput &input(u32 group,const MotionStep &step) const {
        return posed[group*2+unsigned(step.paired() && step.reverse())];
    }

    static void sample(MaterialReport &digest,const Packet &p,Pass &pass) {
        ++pass.packets;
        const auto &palette=p.slots.get(DrawSlots::VertexViews,0);
        for (const auto &b:p.slots.bindings) {
            if (b.stage!=DrawSlots::VertexConstants || !b.view.data || !b.view.data->bytes ||
                b.view.original>=0 || b.view.size()!=InstanceWindow::size) continue;
            auto header=b.view.read();
            if (header.size()!=InstanceWindow::size) continue;
            ++pass.configs;
            digest.word(b.slot);
            digest.digest=crc32c(header.data(),header.size(),digest.digest);
            if (!palette.data || !palette.data->bytes || palette.original>=0 || palette.data->stride!=16) continue;
            auto rows=palette.read();
            for (u32 i=0;i<2;++i) {
                u32 base{};
                std::memcpy(&base,header.data()+80+4*i,sizeof(base));
                // Config bases point three rows before the first matrix.
                if (base<1533 || size_t(base)+6>rows.size()/16) continue;
                digest.word(i);
                digest.digest=crc32c(rows.data()+(size_t(base)+3)*16,48,digest.digest);
                ++(i?pass.history:pass.current);
            }
        }
    }

    void print(u32 round) const {
        std::cout<<"Motion "<<round<<" paired="<<pairs<<" reversedPairs="<<reversals
                 <<" absentActors="<<departures<<'\n';
        for (auto &p:passes)
            std::cout<<"Pass outputs="<<p.outputs<<" extent="<<p.width<<"x"<<p.height
                     <<" inputs="<<p.inputs<<" original="<<p.original<<" hidden="<<p.hidden
                     <<" packets="<<p.packets<<" configs="<<p.configs<<" current="<<p.current
                     <<" history="<<p.history<<'\n';
    }
};
} // namespace ef::audit
