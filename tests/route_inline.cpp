#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}}while(0)

static View buffer(u32 slot,float current) {
    auto d=std::make_shared<Data>();
    d->bytes=std::make_shared<Bytes>(512);
    d->stride=16;d->bufferSerial=21;d->bindingOffset=slot*512;d->bindingLength=512;
    const float previous=current+20;
    const float offsets[]{10,2};
    std::memcpy(d->bytes->data()+4,offsets,sizeof(offsets));
    std::memcpy(d->bytes->data()+14*16,&current,4);
    std::memcpy(d->bytes->data()+6*16,&previous,4);
    return {d,0,512,DrawSlots::source_slot(DrawSlots::VertexConstants,slot)};
}

int main() {
    Scripts vm;
    const auto dir=std::filesystem::path("routed-inline-case/Mods");
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-only,identity-query,identity-config\nentry=actor.ini\n";
    std::ofstream(dir/"actor.efvk")<<R"ini(namespace=Inline
[Constants]
global $idx=0
global $slot=0
global $calls=0
global $cb=3
[NativeSkeletonActor]
bones=1
instances=4
identify=1,0.125,3,1,255
component=0,1,identity
[TextureOverrideSeed]
hash=11111111
match_index_count=3
skeleton=NativeSkeletonActor,0,0,auto,0,vs-cb2,identify
[TextureOverrideShared]
hash=d57259b8
match_index_count=102
skeleton.route=NativeSkeletonActor,vs-cb2,$idx,$slot,CommandListTake
[CommandListTake]
$calls=$calls+1
$cb=first_instance
if first_instance==10
    $cb=4
    vs-cb4=copy vs-cb4
elif first_instance==11
    $cb=3
    vs-cb2=copy vs-cb2
elif first_instance==12
    $cb=3
    vs-cb3=ref vs-cb4
elif first_instance>12
    $cb=4
endif
skeleton=NativeSkeletonActor,0,0,auto,$idx,vs-cb[$cb],constant,1,vs-cb2
vs-cb[$cb]=ref skeleton.config
drawindexed=6,0,0
)ini";
    auto id=buffer(2,90),cb3=buffer(3,13),cb4=buffer(4,14);
    const float a=8,b=30;
    std::memcpy(id.write().data()+48,&a,4);
    std::memcpy(id.write().data()+304,&b,4);
    Input in{0x11111111,3};
    u32 reads=0;
    in.resolve=[&](std::string_view key)->View {
        if (key=="vs-cb2") return id;
        if (key!="vs-cb3" && key!="vs-cb4") return {};
        auto v=key=="vs-cb3"?cb3:cb4;
        v.data=std::make_shared<Data>(*v.data);
        if (in.start==13) v.data->bindingOffset=id.data->bindingOffset;
        if (in.start==14 && ++reads==2) ++v.data->bufferSerial;
        if (in.start==15) return {};
        return v;
    };
    auto seed=[&] {
        vm.load(dir);
        in.hash=0x11111111;in.count=3;in.start=0;in.instances=1;
        vm.execute(in);vm.present();vm.execute(in);
        in.hash=0xd57259b8;in.count=102;
    };
    for (u32 i:{3u,4u}) {
        seed();
        CHECK(vm.stats().nativeEntries==1 && !vm.stats().invalid);
        in.start=i;
        const auto output=vm.execute(in);
        CHECK(!output.failed && output.skip && output.draws.size()==1 && vm.stats().skeletonImports==1);
        const auto values=output.draws.front().slots.get(DrawSlots::VertexConstants,i).read();
        auto source=(i==3?cb3:cb4).read();
        CHECK(values.size()==112 && !std::memcmp(source.data(),values.data(),64));
        CHECK(!std::memcmp(source.data()+14*16,values.data()+64,48));
        CHECK(vm.value("$\\inline\\calls")==1);
    }
    seed();
    for (u32 mode:{2u,5u,10u,11u,12u,13u,14u,15u,4u}) {
        in.start=mode;in.instances=mode==4?2:1;reads=0;
        auto output=vm.execute(in);
        CHECK(!output.failed && !output.skip && output.draws.empty());
        CHECK(!vm.stats().skeletonImports && !vm.stats().errors && vm.value("$\\inline\\calls")==0);
    }
    std::cout<<"CB2 identity with CB3/4 inline poses passed; copies, collisions and mixed batches kept original\n";
}
