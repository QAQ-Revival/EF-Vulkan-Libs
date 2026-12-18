#include "../tools/scene_motion.h"
#include <iostream>

using namespace ef;
using namespace ef::audit;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<"\n";return 1;}}while(0)

static float value(const View &v,size_t offset) {
    float f{};
    std::memcpy(&f,v.read().data()+offset,sizeof(f));
    return f;
}

int main() {
    MotionReport report;
    report.prepare(1);
    MotionStep before{2},after{3};
    const auto &a=report.input(0,before),&b=report.input(0,after);
    CHECK(before.paired() && after.paired() && !before.reverse() && after.reverse());
    before.animate(a,0);
    after.animate(b,0);
    CHECK(value(a.constants,48)<2 && value(b.constants,48)>4 && value(b.constants,256+48)<2);
    constexpr size_t current=(1536+3)*16+12,history=(4096+3)*16+12;
    CHECK(value(a.matrices,current)==value(b.matrices,history));
    CHECK(value(a.matrices,current+6144*16)==value(b.matrices,history+6144*16));
    CHECK(!MotionStep{32}.paired() && !MotionStep{92}.present(0) && MotionStep{96}.present(0));

    auto &pass=report.passes.back();
    Slots slots;
    auto &cb=slots.vsCB[2];
    cb=SceneInput::storage(256);
    const u32 offsets[]={1536,4096};
    std::memcpy(cb.write().data()+80,offsets,sizeof(offsets));
    auto &palette=slots.vs[0];
    palette=a.matrices;
    auto sample=[&] {
        MaterialReport digest;
        const Packet packet{DrawSlots(slots),{6,0,0},1,0};
        MotionReport::sample(digest,packet,pass);
        return digest.digest;
    };
    auto first=sample();
    palette=b.matrices;
    auto second=sample();
    CHECK(first!=second && pass.configs==2 && pass.current==2 && pass.history==2);
    palette.length=1542*16;
    CHECK(second!=sample() && pass.current==3 && pass.history==2);
    // Ignore a game descriptor or an inaccessible view. This section of
    // the report only samples materialized, private script data.
    cb.original=DrawSlots::source_slot(DrawSlots::VertexConstants,2);
    CHECK(sample()==0 && pass.configs==3 && pass.packets==4);
    std::cout<<"Motion sequence: reversed instances, history and private samples passed\n";
}
