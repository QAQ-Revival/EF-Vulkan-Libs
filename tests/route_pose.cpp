#include "script/scripts.h"
#include "script/redirect.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}}while(0)

static View buffer(size_t bytes) {
    auto d=std::make_shared<Data>();
    d->bytes=std::make_shared<Bytes>(bytes);
    d->stride=16;
    return {std::move(d)};
}
template<class T> void put(View &v,size_t offset,T value) {
    std::memcpy(v.write().data()+offset,&value,sizeof(value));
}
template<class T> T read(const View &v,size_t offset) {
    T value{};
    const auto bytes=v.read();
    if (offset<=bytes.size() && sizeof(value)<=bytes.size()-offset) std::memcpy(&value,bytes.data()+offset,sizeof(value));
    return value;
}

int main() {
    const auto dir=std::filesystem::path("routed-pose-case/Mods");
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-only,identity-query\nentry=rig.ini\n";
    std::ofstream(dir/"rig.efvk")<<R"ini(namespace=Test
[Constants]
global $idx=77
global $slot=88
global $cb=2
global $calls=0
global $confirmed=0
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
[TextureOverrideOwner]
hash=aa000001
match_index_count=3
skeleton=NativeSkeletonActor,0,0,auto,0,vs-cb2,identify
$confirmed=$confirmed+1
[TextureOverrideShared]
hash=14530240
match_index_count=96
skeleton.route=NativeSkeletonActor,vs-cb[$cb],$idx,$slot,CommandListOwner
[TextureOverridePartnerSeed]
hash=aa000003
match_index_count=3
skeleton=NativeSkeletonOther,0,0,auto,0,vs-cb2,identify
[TextureOverridePartner]
hash=14530240
match_index_count=96
skeleton.route=NativeSkeletonOther,vs-cb2,$idx,$slot,CommandListPartner
[CommandListPartner]
skeleton=NativeSkeletonOther,0,0,auto,$idx,vs-cb2,vs-t0
vs-cb2=ref skeleton.config
vs-t0=ref skeleton.palette
drawindexed=12,0,0
[CommandListOwner]
$calls=$calls+1
if first_instance==21
    skeleton=NativeSkeletonActor,0,0,auto,1-$idx,vs-cb2,vs-t0
elif first_instance==22
    skeleton=NativeSkeletonOther,0,0,auto,$idx,vs-cb2,vs-t0
elif first_instance==23
    skeleton=NativeSkeletonActor,0,0,auto,$idx,vs-cb3,vs-t0
elif first_instance==24
    vs-cb2=copy vs-cb2
    skeleton=NativeSkeletonActor,0,0,auto,$idx,vs-cb2,vs-t0
elif first_instance==25
    skeleton=NativeSkeletonActor,0,0,auto,$idx,vs-cb2->Region(0,256),vs-t0
elif first_instance==26
    ResourceOriginal=ref vs-cb2
    vs-cb2=null
    skeleton=NativeSkeletonActor,0,0,auto,$idx,ResourceOriginal,vs-t0
else
    $slot=99
    skeleton=NativeSkeletonActor,0,0,auto,$idx,vs-cb[$cb],vs-t0
endif
$chosen=skeleton.slot
vs-cb2=ref skeleton.config
vs-t0=ref skeleton.palette
drawindexed=6,0,0
[TextureOverrideOrdinary]
hash=aa000002
match_index_count=96
handling=skip
skeleton=NativeSkeletonActor,0,0,auto,0,vs-cb2,vs-t0
drawindexed=6,0,0
)ini";

    Scripts vm;
    View config=buffer(512),bones=buffer(2048*16);
    config.original=DrawSlots::source_slot(DrawSlots::VertexConstants,2);
    config.data->bufferSerial=38;config.data->bindingOffset=768;config.data->bindingLength=512;
    for (u32 i=0;i<2;++i) {
        const u32 row=1536+i*32;
        put(config,256*i+80,row);
        put(config,256*i+84,row+16);
        put(bones,(row+3)*16,10.f+i);
        put(bones,(row+19)*16,20.f+i);
    }
    Input in;
    u32 reads=0;
    in.resolve=[&](std::string_view name)->View {
        if (name=="vs-t0") return bones;
        if (name!="vs-cb2" && name!="vs-cb3") return {};
        // Real game descriptor resolutions return distinct wrappers.
        auto v=config;
        v.data=std::make_shared<Data>(*config.data);
        if (++reads>1) {
            if (in.start==27) ++v.data->bufferSerial;
            if (in.start==28) v.data->bindingOffset+=256;
            if (in.start==29) {v.data->bytes=std::make_shared<Bytes>(*config.data->bytes);put(v,48,9.f);}
        }
        return v;
    };
    auto draw=[&](u32 hash,float x,float y,u32 start=0) {
        in.hash=hash;in.count=hash==0xaa000001 || hash==0xaa000003?3:96;
        in.instances=in.count==3?1:2;in.start=start;reads=0;
        put(config,48,x);put(config,304,y);
        return vm.execute(in);
    };
    auto seed=[&] {
        vm.load(dir);
        draw(0xaa000001,8,0);
        vm.present();
        draw(0xaa000001,8,0);
    };
    const auto value=[&](std::string name){return vm.value("$\\test\\"+name);};
    seed();
    CHECK(vm.stats().nativeEntries==1 && !vm.stats().invalid && value("confirmed")==1);
    const auto mixed=draw(0x14530240,8,88,7);
    CHECK(mixed.skip && !mixed.failed && mixed.draws.size()==2 && vm.stats().skeletonImports==1);
    CHECK(mixed.draws[0].draw.count==96 && mixed.draws[0].start==8 && mixed.draws[0].instances==1);
    CHECK(mixed.draws[0].slots.bindings.empty() && mixed.draws[1].draw.count==6);
    CHECK(value("calls")==1 && value("idx")==77 && value("slot")==88 && value("chosen")==0);
    const auto palette=[](const Output &o)->const View &{return o.draws.at(1).slots.get(DrawSlots::VertexViews,0);};
    CHECK(read<float>(palette(mixed),1536*16)==10.f && read<float>(palette(mixed),1539*16)==20.f);
    vm.present();
    const auto reverse=draw(0x14530240,88,8,11);
    CHECK(reverse.skip && reverse.draws.size()==2 && reverse.draws[0].start==11);
    CHECK(read<float>(palette(reverse),1536*16)==11.f && read<float>(palette(reverse),1539*16)==21.f);
    CHECK(read<float>(palette(mixed),1536*16)==10.f);
    auto header=reverse.draws[1].slots.get(DrawSlots::VertexConstants,2);
    CHECK(read<float>(header,48)==8.f && read<u32>(header,80)==1533 && read<u32>(header,84)==1536);
    vm.present();
    CHECK(!draw(0x14530240,8,88).skip && value("calls")==2); // no read refresh
    seed();
    CHECK(draw(0x14530240,8,88).skip);
    vm.present();
    draw(0xaa000001,88,0);
    CHECK(value("confirmed")==1); // the stranger got no evidence from the route
    seed();
    for (u32 mode:{21,22,23,24,25,27,28,29}) {
        const auto rejected=draw(0x14530240,8,88,mode);
        CHECK(!rejected.failed && !rejected.skip && rejected.draws.empty() && value("calls")==0);
        CHECK(!vm.stats().skeletonImports && !vm.stats().errors);
    }
    CHECK(!draw(0x14530240,8,8).skip && !value("calls"));
    CHECK(draw(0x14530240,8,88,26).draws.size()==2 && value("calls")==1);
    CHECK(!draw(0xaa000002,8,88).skip); // outside a callback the whole batch must still resolve
    vm.load(dir);
    for (unsigned frame=0;frame<2;++frame) {
        draw(0xaa000001,8,0);
        draw(0xaa000003,88,0);
        if (!frame) vm.present();
    }
    // Both layouts own slot zero. A reversed shared draw must keep their
    // palettes independent even though the two records use the same CB.
    // Another Mod can have private colour passes enabled on the device.
    struct Private final : RedirectBatch {
        Private():RedirectBatch(true) {}
        bool accept(const Input &,const Output &,std::span<const TargetCommand>) noexcept override {return false;}
    } batch;
    in.redirect=&batch;
    auto shared=draw(0x14530240,88,8,17);
    CHECK(!shared.failed && shared.skip && shared.draws.size()==2 && vm.stats().skeletonImports==2);
    CHECK(shared.draws[0].draw.count==12 && shared.draws[1].draw.count==6);
    CHECK(read<float>(shared.draws[0].slots.get(DrawSlots::VertexViews,0),1536*16)==10.f);
    CHECK(read<float>(palette(shared),1536*16)==11.f);
    std::cout<<"Routed pose: 96,6 both orders; source, slot, lifetime and evidence guards passed\n";
}
