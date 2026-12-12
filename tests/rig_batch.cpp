#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;}} while(0)

namespace {
View make(size_t bytes) {
    View v{std::make_shared<Data>()};
    v.data->bytes=std::make_shared<Bytes>(bytes);
    return v;
}
template<class T> void put(const View &v,size_t offset,T value) {
    std::memcpy(v.write().data()+offset,&value,sizeof(value));
}
float read(const Packet &packet,u32 row) {
    auto b=packet.slots.get(DrawSlots::VertexViews,0).read();
    if (size_t(row)*16>=b.size()) return -1;
    float f{};
    std::memcpy(&f,b.data()+row*16,sizeof(f));
    return f;
}
}
int main() {
    namespace fs=std::filesystem;
    auto mods=fs::path("rig-batch-case/Mods"),dir=mods/"pack";
    fs::create_directories(dir);
    std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity\nentry=body.ini\n";
    std::ofstream(dir/"body.efvk")<<R"(namespace=Actors
[Constants]
global $accepted=0
[NativeSkeletonBody]
bones=1
instances=2
identify=1,0.125,3,1,255
component=0,1,identity
[TextureOverrideActors]
hash=10000001
match_index_count=3
handling=skip
$accepted=$accepted+1
ResourceConfig=ref vs-cb2
ResourceMatrices=ref vs-t0
skeleton=NativeSkeletonBody,0,0,auto,0,ResourceConfig,ResourceMatrices
$left=skeleton.slot
vs-cb2=ref skeleton.config
vs-t0=ref skeleton.palette
drawindexed=3,0,0
skeleton=NativeSkeletonBody,0,0,auto,1,ResourceConfig,ResourceMatrices
$right=skeleton.slot
vs-cb2=ref skeleton.config
vs-t0=ref skeleton.palette
drawindexed=3,0,0
)";
    Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().features.identity);
    auto config=make(512),matrices=make(1800*16);
    auto actors=[&](float a,float b,bool history) {
        put(config,48,a);put(config,256+48,b);
        put(config,80,1536u);put(config,256+80,1600u);
        put(config,84,history?1650u:0u);put(config,256+84,history?1700u:0u);
        put(matrices,1539*16,a+1);put(matrices,1603*16,b+1);
        put(matrices,1653*16,a+2);put(matrices,1703*16,b+2);
    };
    Input in{0x10000001,3,0,2};
    in.resolve=[&](std::string_view n) {return n=="vs-cb2"?config:n=="vs-t0"?matrices:View{};};
    actors(10,20,true);
    auto first=vm.execute(in);
    CHECK(!first.failed && !first.skip && first.draws.empty());
    CHECK(vm.value("$\\actors\\accepted")==0);
    vm.present();
    auto known=vm.execute(in);
    CHECK(!known.failed && known.skip && known.draws.size()==2);
    CHECK(vm.value("$\\actors\\left")==0 && vm.value("$\\actors\\right")==1);
    CHECK(read(known.draws[1],1536)==11 && read(known.draws[1],1542)==21);
    vm.present();
    actors(20,10,true);
    auto swapped=vm.execute(in);
    CHECK(swapped.draws.size()==2 && vm.value("$\\actors\\left")==1 && vm.value("$\\actors\\right")==0);
    CHECK(read(swapped.draws[1],1536)==11 && read(swapped.draws[1],1542)==21);
    vm.present();
    actors(10,10,true);
    auto ambiguous=vm.execute(in);
    CHECK(!ambiguous.failed && !ambiguous.skip && ambiguous.draws.empty());
    CHECK(vm.stats().identityAmbiguous==1 && vm.value("$\\actors\\accepted")==2);
    vm.present();vm.present();
    actors(30,40,false);
    CHECK(!vm.execute(in).skip);
    vm.present();
    auto recycled=vm.execute(in);
    CHECK(recycled.draws.size()==2 && vm.stats().identityRecycled==2);
    CHECK(read(recycled.draws[0],1542)==0 && read(recycled.draws[0],1545)==0);
    CHECK(read(recycled.draws[1],1536)==31 && read(recycled.draws[1],1539)==0);
    CHECK(read(known.draws[1],1539)==12 && !vm.stats().errors);

    // The same actors now supply inline matrices with an unrelated header.
    // Both headers contain the same coordinate, while CB2 carries their real
    // positions through an already offset view. Submit them in reverse order.
    std::ofstream(dir/"body.efvk")<<R"(namespace=Actors
[NativeSkeletonBody]
bones=1
instances=2
identify=1,0.125,3,1,255
component=0,1,identity
[TextureOverrideInline]
hash=10000001
handling=skip
skeleton=NativeSkeletonBody,0,0,auto,0,vs-cb4,constant,1,vs-cb2
$slot=skeleton.slot
vs-cb4=ref skeleton.config
drawindexed=3,0,0
)";
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-config\nentry=body.ini\n";
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().features.identityConfig);
    auto position=make(512),header=make(24*16);
    put(position,48,-500.f);
    position.offset=256;position.length=256;
    put(header,0,99.f);put(header,4,10.f);put(header,8,1.f);put(header,48,900.f);
    in.instances=1;
    in.resolve=[&](std::string_view n) {return n=="vs-cb2"?position:n=="vs-cb4"?header:View{};};
    auto actor=[&](float x) {
        put(position,48,x);put(header,14*16,x+1);
        return vm.execute(in);
    };
    CHECK(!actor(10).skip && !actor(20).skip);
    vm.present();
    auto second=actor(20);
    CHECK(second.skip && second.draws.size()==1 && vm.value("$\\actors\\slot")==1);
    auto bones=second.draws[0].slots.get(DrawSlots::VertexConstants,4).read();
    CHECK(bones.size()==112 && !std::memcmp(bones.data(),header.read().data(),64));
    CHECK(!std::memcmp(bones.data()+64,header.read().data()+14*16,48));
    CHECK(actor(10).skip && vm.value("$\\actors\\slot")==0);
    position.length=59;
    CHECK(!vm.execute(in).skip);
    position={};
    CHECK(!vm.execute(in).skip && !vm.stats().errors);
    return 0;
}
