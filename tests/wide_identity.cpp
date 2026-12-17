#include "rig/identity.h"
#include "script/scripts.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<" "<<#x<<"\n";return 1;}}while(0)

int main() {
    rig::IdentityPool pool;
    CHECK(!pool.reset({.slots=40}));
    CHECK(!pool.reset({.slots=65,.wide=true}));
    CHECK(!pool.reset({.minComponents=65,.wide=true}));
    CHECK(pool.reset({.slots=64,.minComponents=3,.wide=true}));
    std::array<rig::Observation,64> input;
    std::array<rig::Identity,64> output;
    for (u32 i=0;i<64;++i) input[i]={std::array{float(i),0.f,0.f},0,1};
    CHECK(pool.resolve(1,input,output));
    for (auto &item:input) item.component=16;
    CHECK(pool.resolve(1,input,output));
    std::reverse(input.begin(),input.end());
    CHECK(pool.resolve(2,input,output));
    CHECK(std::none_of(output.begin(),output.end(),[](auto &x){return x.slot.has_value();}));
    for (auto &item:input) item.component=63;
    CHECK(pool.resolve(2,input,output));
    for (u32 i=0;i<64;++i) CHECK(output[i].slot==63-i);
    input[1].position=input[0].position;
    CHECK(pool.resolve(2,input,output));
    CHECK(output[0].reason==rig::IdentityReason::Ambiguous && output[1].reason==rig::IdentityReason::Ambiguous);
    CHECK(output[32].slot==31 && output[63].slot==0);
    input[0].component=64;
    CHECK(pool.resolve(3,input,output) && !output[0].slot && output[1].slot==63);
    const auto old=output[1].generation;
    for (u32 i=0;i<64;++i) input[i]={std::array{128.f+float(i),0.f,0.f},0,1};
    CHECK(pool.resolve(6,input,output) && !output[63].slot && output[63].generation!=old);
    CHECK(output[63].reason==rig::IdentityReason::Expired);

    namespace fs=std::filesystem;
    const auto mods=fs::path("wide-identity-case/Mods");
    fs::create_directories(mods);
    Scripts scripts;
    auto load=[&](u32 parts,const char *declarations,bool capability=true) {
        std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-only,identity-components"
            <<(capability?",wide-identity":"")<<"\nentry=body.ini\n";
        std::ofstream file(mods/"body.efvk");
        file<<"namespace=Wide\n[NativeSkeletonRig]\nbones="<<parts
            <<"\ninstances=40\nidentify=2,0.125,3,1,255\n"<<declarations;
        for (u32 i=0;i<parts;++i) file<<"component="<<i<<",1,identity\n";
        file<<R"([TextureOverrideStart]
hash=23456781
handling=skip
skeleton=NativeSkeletonRig,0,0,auto,0,vs-cb2,identify
drawindexed=3,0,0
[TextureOverrideLookup]
hash=23456782
handling=skip
skeleton=NativeSkeletonRig,16,0,auto,0,vs-cb2,identify
$first=skeleton.slot
skeleton=NativeSkeletonRig,16,0,auto,39,vs-cb2,identify
$last=skeleton.slot
drawindexed=3,0,0
[TextureOverrideImport]
hash=23456783
handling=skip
skeleton=NativeSkeletonRig,16,0,auto,0,vs-cb2,vs-t0
vs-t0=ref skeleton.palette
drawindexed=3,0,0
)";
        file.close();
        scripts.load(mods);
        return scripts.stats().nativeEntries==1 && !scripts.stats().fallbackPacks;
    };
    CHECK(!load(18,"identity_bits=64\n",false));
    CHECK(!load(18,""));
    CHECK(!load(18,"identity_bits=32\n"));
    CHECK(!load(18,"identity_bits=64\nidentity_bits=64\n"));
    CHECK(!load(18,"identity_bits=64\nidentity_component=16,1\n"));
    CHECK(!load(18,"identity_bits=64\nidentity_component=64,1\n"));
    View config{std::make_shared<Data>()},bones{std::make_shared<Data>()};
    bones.data->bytes=std::make_shared<Bytes>(1800*16);
    config.data->bytes=std::make_shared<Bytes>(40*256);
    const float marker=9,previous=11;
    // The rolling stream starts with a root matrix before bone zero.
    std::memcpy(bones.write().data()+1539*16,&marker,4);
    std::memcpy(bones.write().data()+1603*16,&previous,4);
    auto positions=[&](bool flip) {
        auto b=config.write();
        for (u32 i=0;i<40;++i) {
            float root=float(flip?39-i:i);
            const u32 lanes[]{1536,1600};
            std::memcpy(b.data()+i*256+48,&root,4);
            std::memcpy(b.data()+i*256+80,lanes,8);
        }
    };
    Input in{0,3,0,40};
    in.resolve=[&](std::string_view key){return key=="vs-cb2"?config:key=="vs-t0"?bones:View{};};
    auto draw=[&](u32 stage){in.hash=0x23456780+stage;return scripts.execute(in);};
    for (bool rigid:{false,true}) {
        CHECK(rigid?load(16,"identity_component=16,4\nidentity_bits=64\n"):load(18,"identity_bits=64\n"));
        CHECK(scripts.stats().features.wideIdentity);
        positions(false);
        CHECK(!draw(1).skip && !draw(2).skip);
        scripts.present();
        positions(true);
        const auto pair=draw(2);
        CHECK(pair.skip && !pair.failed && pair.draws.size()==1);
        CHECK(scripts.value("$\\wide\\first")==39 && scripts.value("$\\wide\\last")==0);
        auto result=draw(3);
        if (rigid) CHECK(!result.skip && !result.failed && !scripts.stats().skeletonImports);
        else {
            CHECK(result.skip && !result.failed && result.draws.size()==1 && scripts.stats().skeletonImports==1);
            const auto bytes=result.draws[0].slots.get(DrawSlots::VertexViews,0).read();
            const auto current=(1536+39*18*6+16*3)*16;
            const auto history=current+18*3*16;
            CHECK(bytes.size()>=history+4 && !std::memcmp(bytes.data()+current,&marker,4));
            CHECK(!std::memcmp(bytes.data()+history,&previous,4));
        }
    }
    std::cout<<"slots=64 conflict=63 independent=0,16,63 reversed=39,0 pose16=ok rigid16=ok\n";
}
