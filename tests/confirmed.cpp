#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}}while(0)

namespace {
View buffer(size_t n) {
    auto d=std::make_shared<Data>();
    d->bytes=std::make_shared<Bytes>(n);
    d->stride=16;
    return {std::move(d)};
}
template<class T> void put(View &v,size_t offset,T x) {
    std::memcpy(v.write().data()+offset,&x,sizeof(x));
}
}

int main() {
    const auto dir=std::filesystem::path("confirmed-case/Mods");
    std::filesystem::create_directories(dir);
    auto manifest=[&](bool enabled) {
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-only,identity-query,identity-config"
            <<(enabled?",identity-confirmed":"")<<"\nentry=actor.ini\n";
    };
    std::ofstream(dir/"actor.efvk")<<R"ini(namespace=Forms
[Constants]
global $slot=-1
global $idx=0
global $owner=0
global $taken=0
[NativeSkeletonActor]
bones=1
instances=4
identify=1,0.125,3,1,255
component=0,1,identity
[NativeSkeletonOther]
bones=1
instances=4
identify=1,0.125,3,1,255
component=0,1,identity
[TextureOverrideSeed]
hash=aa000001
match_index_count=3
skeleton=NativeSkeletonActor,0,0,auto,0,vs-cb2,identify
$owner=$owner+1
[TextureOverrideMixed]
hash=14530240
match_index_count=96
$idx=(first_instance==1)
if first_instance!=4
    skeleton.lookup=NativeSkeletonActor,vs-cb[2],$idx,$slot
endif
handling=skip
if instance_count==2
    drawindexed=12,0,0
endif
if first_instance==5
    skeleton.lookup=NativeSkeletonActor,vs-cb2,1,$slot
elif first_instance==6
    vs-cb2=copy vs-cb2
endif
$slot=99
if first_instance==7
    skeleton=NativeSkeletonActor,0,0,confirmed,1-$idx,vs-cb2,vs-t0
elif first_instance==8
    skeleton=NativeSkeletonOther,0,0,confirmed,$idx,vs-cb2,vs-t0
elif first_instance==9
    skeleton=NativeSkeletonActor,0,0,confirmed,$idx,vs-cb3,vs-t0
elif first_instance==10
    skeleton=NativeSkeletonActor,0,0,confirmed,$idx,vs-cb2->Region(0,256),vs-t0
elif first_instance==11
    skeleton=NativeSkeletonActor,0,0,auto,$idx,vs-cb2,vs-t0
elif first_instance==12
    skeleton=NativeSkeletonActor,0,0,confirmed,$idx,vs-cb4,constant,1,vs-cb2
else
    skeleton=NativeSkeletonActor,0,0,confirmed,$idx,vs-cb2,vs-t0
endif
$taken=skeleton.slot+1
vs-cb2=ref skeleton.config
vs-t0=ref skeleton.palette
drawindexed=6,0,0
)ini";

    Scripts vm;
    manifest(false);
    vm.load(dir);
    CHECK(vm.stats().fallbackPacks==1 && !vm.stats().nativeEntries);
    manifest(true);
    View config=buffer(512),bones=buffer(1800*16),pose=buffer(512);
    config.original=DrawSlots::source_slot(DrawSlots::VertexConstants,2);
    config.data->bufferSerial=50;config.data->bindingLength=512;
    pose.original=DrawSlots::source_slot(DrawSlots::VertexConstants,4);
    pose.data->bufferSerial=51;pose.data->bindingLength=512;
    put(pose,4,10.f);put(pose,8,2.f);put(pose,14*16,19.f);
    for (u32 i=0;i<2;++i) {
        const u32 row=1536+i*32;
        put(config,256*i+80,row);put(config,256*i+84,row+16);
        put(bones,(row+3)*16,10.f+i);
    }
    Input in;
    u32 reads{};
    in.resolve=[&](std::string_view name)->View {
        if (name=="vs-t0") return bones;
        if (name=="vs-cb4") return pose;
        if (name!="vs-cb2" && name!="vs-cb3") return {};
        auto v=config;
        v.data=std::make_shared<Data>(*config.data);
        if (++reads>1) {
            if (in.start==13) ++v.data->bufferSerial;
            if (in.start==14) ++v.data->bindingOffset;
            if (in.start==15 || in.start==16) {
                v.data->bytes=std::make_shared<Bytes>(*v.data->bytes);
                const float x=in.start==15?8.01f:8.f;
                std::memcpy(v.data->bytes->data()+(in.start==15?48:304),&x,4);
            }
        }
        return v;
    };
    auto draw=[&](float a,float b,u32 mode=0,bool owner=false) {
        in.hash=owner?0xaa000001:0x14530240;
        in.count=owner?3:96;in.instances=owner || mode==12?1:2;
        in.start=mode;reads=0;
        put(config,48,a);put(config,304,b);
        return vm.execute(in);
    };
    auto seed=[&]() {
        vm.load(dir);
        draw(8,0,0,true);
        vm.present();
        draw(8,0,0,true);
    };
    auto matrix=[](const Output &o) {
        const auto view=o.draws.back().slots.get(DrawSlots::VertexViews,0);
        float x{};
        if (view.size()>=1537*16) std::memcpy(&x,view.read().data()+1536*16,4);
        return x;
    };
    seed();
    CHECK(vm.stats().features.identityConfirmed && vm.stats().nativeEntries==1 && !vm.stats().invalid);
    const auto a=draw(8,88);
    CHECK(!a.failed && a.skip && a.draws.size()==2 && vm.stats().skeletonImports==1);
    CHECK(a.draws[0].draw.count==12 && a.draws[1].draw.count==6 && matrix(a)==10.f);
    CHECK(vm.value("$\\forms\\taken")==1);
    vm.present();
    auto b=draw(88,8,1);
    CHECK(b.draws.size()==2 && matrix(b)==11.f && matrix(a)==10.f);
    vm.present();
    CHECK(draw(8,88).draws.empty()); // confirmed reads did not extend lifetime
    seed();
    CHECK(draw(8,88).draws.size()==2);
    vm.present();
    draw(88,0,0,true);
    CHECK(vm.value("$\\forms\\owner")==1); // no evidence from the other form
    seed();
    CHECK(draw(8,88,12).draws.size()==1 && vm.stats().skeletonImports==1);
    for (u32 mode:{4,5,6,7,8,9,10,11,13,14,15,16}) {
        seed();
        if (mode==4) CHECK(draw(8,88).draws.size()==2);
        const auto imports=vm.stats().skeletonImports;
        const auto rejected=draw(8,88,mode);
        CHECK(!rejected.failed && !rejected.skip && rejected.draws.empty());
        CHECK(vm.stats().skeletonImports==imports && !vm.stats().errors);
    }
    seed();
    CHECK(draw(8,8).draws.empty() && draw(88,77).draws.empty());
    std::cout<<"Confirmed mixed records: both orders, inline, overlap, stale grant and lifetime passed\n";
}
