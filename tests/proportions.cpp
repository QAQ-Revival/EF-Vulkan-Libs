#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>
using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}} while(0)
namespace {
using Point=std::array<float,4>;
View buffer(u32 size,u32 stride=16) {
    View v{std::make_shared<Data>()};
    v.data->stride=stride;
    v.data->bytes=std::make_shared<Bytes>(size*stride);
    return v;
}
void put(const View &v,size_t i,Point p) {
    std::memcpy(v.write().data()+i*v.data->stride,p.data(),16);
}
Point get(const View &v,size_t i) {
    Point p{};
    if (v.data && v.read().size()>=i*v.data->stride+16)
        std::memcpy(p.data(),v.read().data()+i*v.data->stride,16);
    return p;
}
}

int main() {
    auto mods=fs::path("proportions-case/Mods"),dir=mods/"Avatar";
    fs::create_directories(dir);
    std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,proportions\nentry=avatar.ini\n";
    std::ofstream(dir/"avatar.efvk")<<R"(
[ResourceConfig]
[ResourceHead]
[TextureOverrideProportions]
hash=80000001
match_index_count=3
handling=skip
height=ResourceConfig,vs-cb2,1.5,2
head=ResourceHead,vb0,vs-t2,vs-cb2,vs-t0,1,2,0.5
vb0=ref ResourceHead
vs-cb2=ref ResourceConfig
draw=from_caller
)";
    Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().features.proportions && !vm.stats().invalid);
    auto config=buffer(32),bones=buffer(4),grid=buffer(12),mesh=buffer(4097,40);
    put(config,0,{1,2,3,4});put(config,6,{4,2,1,8});put(config,3,{100,200,300,400});
    put(config,16,{2,4,6,8});put(config,22,{8,4,2,9});
    put(bones,1,{0,-2,0,4});put(bones,2,{2,0,0,2});put(bones,3,{0,0,2,0});
    put(grid,0,{0,0,0,2});put(grid,1,{1,1,1,2});put(grid,2,{1,1,1,0});
    for (unsigned i=0;i<8;++i) put(grid,4+i,{float(i&1),float((i>>1)&1),float(i>>2),0});
    put(mesh,0,{1.5f,1.25f,.75f,33});put(mesh,4096,{1.5f,1.25f,.75f,42});
    Input in{0x80000001,3};
    in.resolve=[&](std::string_view n){return n=="vs-cb2"?config:n=="vs-t0"?bones:n=="vs-t2"?grid:n=="vb0"?mesh:View{};};
    auto result=vm.execute(in);
    CHECK(!result.failed && result.skip && result.draws.size()==1);
    const auto &slots=result.draws.front().slots;
    const auto &transformed=slots.get(DrawSlots::VertexConstants,2);
    CHECK((get(transformed,0)==Point{1.5f,3,4.5f,4}));
    CHECK((get(transformed,6)==Point{6,3,1.5f,8}));
    CHECK(get(transformed,3)==get(config,3));
    CHECK((get(transformed,16)==Point{3,6,9,8}));
    CHECK((get(transformed,22)==Point{12,6,3,9}));
    CHECK((get(slots.vb[0],0)==Point{1.25f,1.375f,1.125f,33}));
    CHECK((get(slots.vb[0],4096)==Point{1.25f,1.375f,1.125f,42}));
    CHECK((get(mesh,4096)==Point{1.5f,1.25f,.75f,42} && get(config,0)==Point{1,2,3,4}));
    grid.length=11*16;
    auto bad=vm.execute(in);
    CHECK(bad.failed && bad.draws.empty() && !bad.skip);
    CHECK((get(slots.vb[0],0)==Point{1.25f,1.375f,1.125f,33}));
    CHECK(vm.stats().dispatches==0);
    return 0;
}
