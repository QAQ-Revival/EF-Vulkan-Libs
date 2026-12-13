#include "script/scripts.h"
#include "rig/skeleton.h"
#include <cstring>
#include <fstream>
#include <iostream>
using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)){std::cerr<<"line "<<__LINE__<<": "<<#x<<"\n";return 1;}}while(0)
namespace {
View buffer(size_t n) {
    View v{std::make_shared<Data>()};
    v.data->stride=16;v.data->bytes=std::make_shared<Bytes>(n*16);
    return v;
}
void put(View &v,size_t pos,auto num) {std::memcpy(v.write().data()+pos,&num,sizeof(num));}
float get(const View &v,size_t row,u32 column=0) {
    float x;
    std::memcpy(&x,v.read().data()+row*16+4*column,sizeof(x));
    return x;
}
}

int main() {
    // A right multiplication with both a non-diagonal basis and translation.
    const std::array<float,16> correction{2,1,0,0, 0,1,0,0, 0,0,1,0, 3,0,0,1};
    auto table=buffer(4);
    put(table,0,correction);
    rig::Layout layout{2,2,{{0,1,{{},{}},{{},table}},{1,1,{{}}}}};
    rig::Skeleton rig;
    CHECK(rig.reset(layout));
    put(table,0,100.f); // Mutating the original table cannot affect the installed copy.
    auto cfg=buffer(16),palette=buffer(1600);
    put(cfg,80,1536u);put(cfg,84,0u);
    put(palette,1539*16,2.f);put(palette,1539*16+12,5.f);
    put(palette,1555*16,4.f);put(palette,1555*16+12,8.f);
    rig::Input in;
    in.frame=1;in.lod=1;in.slot=1;in.config=cfg;in.matrices=palette;in.source=rig::Source::Rolling;
    auto first=rig.update(in);
    CHECK(first.mask()==1 && first.currentRow==1548);
    auto pinned=rig.record();
    CHECK(get(pinned,1548)==19 && get(pinned,1548,1)==2 && get(pinned,1548,3)==5);
    CHECK(get(pinned,1536)==0 && get(pinned,1554)==0);
    CHECK(rig.update(in).status==rig::Status::Reused && rig.record().data==pinned.data);
    put(cfg,84,1552u);
    CHECK(rig.update(in).mask()==3);
    CHECK(get(rig.record(),1548)==19 && get(rig.record(),1554)==32);
    CHECK(get(pinned,1554)==0);
    in.component=1;in.lod=0;
    CHECK(rig.update(in).status==rig::Status::Imported);
    auto previous=rig.record();
    CHECK(get(previous,1548)==19 && get(previous,1551)==2 && get(previous,1554)==32);
    in.component=0;
    CHECK(rig.update(in).status==rig::Status::Imported);
    CHECK(get(rig.record(),1548)==2 && get(rig.record(),1554)==4 && get(previous,1548)==19);
    auto invalid=layout;
    invalid.components[0].corrections[1].length=48;
    CHECK(!rig.reset(invalid) && get(rig.record(),1548)==2);
    put(table,0,std::numeric_limits<float>::infinity());
    CHECK(!rig.reset(layout));

    auto dir=fs::path("bind-correction/Mods");
    fs::create_directories(dir);
    std::ofstream(dir/"matrix.buf",std::ios::binary).write((const char*)correction.data(),64);
    std::ofstream(dir/"actor.efvk")<<R"([NativeSkeletonModel]
bones=2
instances=2
bind_correction=0,1,ResourceMatrix
component=0,1,identity,identity
component=1,1,identity
[ResourceMatrix]
type=StructuredBuffer
stride=16
filename=matrix.buf
[TextureOverrideHidden]
hash=1234aaaa
match_index_count=3
skeleton.observe=NativeSkeletonModel,0,1,1,0,vs-cb2,vs-t0
[TextureOverrideConsumer]
hash=1234bbbb
match_index_count=3
handling=skip
skeleton=NativeSkeletonModel,1,0,1,0,vs-cb2,vs-t0
vs-t0=ref skeleton.palette
draw=from_caller
)";
    auto load=[&](bool enabled) {
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,pose-status"
            <<(enabled?",bind-correction":"")<<"\nentry=actor.ini\n";
    };
    Scripts vm;
    load(false);vm.load(dir);CHECK(vm.stats().fallbackPacks==1);
    load(true);vm.load(dir);CHECK(vm.stats().nativeEntries==1 && !vm.stats().fallbackPacks);
    Input i{0x1234aaaa,3};
    i.resolve=[&](std::string_view key){return key=="vs-t0"?palette:key=="vs-cb2"?cfg:View{};};
    auto hidden=vm.execute(i);
    CHECK(hidden.skip && hidden.draws.empty() && !hidden.failed);
    i.hash=0x1234bbbb;
    auto o=vm.execute(i);
    CHECK(o.draws.size()==1 && !o.failed);
    auto &v=o.draws[0].slots.get(DrawSlots::VertexViews,0);
    CHECK(get(v,1548)==19 && get(v,1554)==32 && get(v,1551)==2);
    std::ofstream(dir/"matrix.buf",std::ios::binary).write((const char*)correction.data(),48);
    vm.load(dir);
    CHECK(vm.stats().fallbackPacks==1 && !vm.stats().nativeEntries);
}
