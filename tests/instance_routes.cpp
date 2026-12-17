#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>
using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do { if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;} } while(0)

int main() {
    const auto root=fs::path("instance-route-case/Mods");
    auto pack=[&](const std::string &name,bool capability=true,bool missing=false) {
        const auto dir=root/name;
        fs::create_directories(dir);
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-only"
            <<(capability?",identity-query":"")<<"\nentry=actor.ini\n";
        std::ofstream file(dir/"actor.efvk");
        file<<"namespace="<<name<<"\n"<<R"([Constants]
global $record=77
global $slot=88
global $calls=0
global $cb=2
[NativeSkeletonActor]
bones=1
instances=4
identify=1,0.125,3,1,255
component=0,1,identity
[ResourceConstant]
type=Buffer
format=R32_UINT
array=64
[TextureOverrideSeed]
hash=)"<<(name=="a"?"11111111":"22222222")<<R"(
match_index_count=9
skeleton=NativeSkeletonActor,0,0,auto,0,vs-cb2,identify
[TextureOverrideShared]
hash=1234abcd
match_index_count=9
skeleton.lookup=NativeSkeletonActor,vs-cb[$cb],1,$slot_b
skeleton.lookup=NativeSkeletonActor,vs-cb2,3,$slot_a
skeleton.lookup=NativeSkeletonActor,vs-cb2,19,$outside
skeleton.route=NativeSkeletonActor,vs-cb[$cb],$record,$slot,CommandList)"<<(missing?"Bad":"Body")<<R"(
[CommandListBody]
$calls=$calls+1
$selected=$record
$confirmed=$slot
vs-cb2=ref ResourceConstant
skeleton.lookup=NativeSkeletonActor,vs-cb2,$record,$again
)";
        if (name=="b") file<<"if first_instance==11\n  handling=skip\nelif first_instance!=12\n";
        file<<"if first_instance==15\ndraw=from_caller\nelse\n"
              "drawindexedinstanced=INDEX_COUNT,1,FIRST_INDEX,FIRST_VERTEX,FIRST_INSTANCE+$record\nendif\n";
        if (name=="b") file<<"endif\n";
        file<<"[TextureOverridePeek]\nhash=99999999\n"
              "$visits=$visits+1\nskeleton.lookup=NativeSkeletonActor,vs-cb2,0,$peek\n";
    };
    Scripts vm;
    pack("a",false);vm.load(root);
    CHECK(vm.stats().fallbackPacks==1);
    pack("a",true,true);vm.load(root);
    CHECK(vm.stats().fallbackPacks==1);
    pack("a");pack("b");vm.load(root);
    CHECK(vm.stats().nativeEntries==2 && !vm.stats().fallbackPacks && vm.stats().features.identityQuery);
    View cfg{std::make_shared<Data>()};
    cfg.data->bytes=std::make_shared<Bytes>(4*256);
    Input in{0,9,2};
    in.base=4;
    bool matrices=false;
    in.resolve=[&](std::string_view slot) {
        if (slot=="vs-t0") matrices=true;
        return slot=="vs-cb2"?cfg:View{};
    };
    auto call=[&](u32 hash,std::initializer_list<float> positions,u32 start=0) {
        auto bytes=cfg.write();
        size_t at=48;
        for (auto x:positions) {std::memcpy(bytes.data()+at,&x,4);at+=256;}
        in.hash=hash;in.instances=u32(positions.size());in.start=start;
        return vm.execute(in);
    };
    auto value=[&](std::string key){return vm.value("$\\"+key);};
    for (int frame=0;frame<2;++frame) {
        CHECK(!call(0x11111111,{10,30}).failed);
        CHECK(!call(0x22222222,{20,30}).failed);
        if (!frame) vm.present();
    }
    auto batch=call(0x1234abcd,{40,20,30,10},7);
    std::cout<<"matched="<<batch.matched<<" skip="<<batch.skip<<" failed="<<batch.failed
             <<" packets="<<batch.draws.size()<<" calls="<<value("a\\calls")<<","<<value("b\\calls")
             <<" slots="<<value("a\\slot_a")<<","<<value("b\\slot_b")
             <<" prior="<<vm.stats().identityOriginal<<" matches="<<vm.stats().matches<<'\n';
    CHECK(!batch.failed && batch.skip && batch.draws.size()==4);
    auto &p=batch.draws;
    CHECK(p[0].start==7 && p[1].start==9 && p[2].start==8 && p[3].start==10);
    for (auto &part:p) CHECK(part.instances==1 && part.draw.count==9 && part.draw.first==2 && part.draw.base==4);
    CHECK(p[0].slots.bindings.empty() && p[1].slots.bindings.empty());
    CHECK(p[2].slots.bindings.size()==1 && p[3].slots.bindings.size()==1);
    CHECK(value("a\\slot_a")==0 && value("a\\slot_b")==-1 && value("b\\slot_a")==-1 && value("b\\slot_b")==0);
    CHECK(value("a\\calls")==1 && value("b\\calls")==1 && value("b\\outside")==-1);
    CHECK(value("a\\again")==0 && value("b\\again")==0); // original CB after the override
    CHECK(value("a\\record")==77 && value("b\\slot")==88);
    auto hidden=call(0x1234abcd,{10,20,30,40},11);
    CHECK(hidden.skip && hidden.draws.size()==3 && hidden.draws[0].start==13 &&
          hidden.draws[1].start==14 && hidden.draws[2].start==11);
    auto declined=call(0x1234abcd,{10,20},12);
    CHECK(declined.skip && declined.draws.size()==2 && declined.draws[0].start==13 && declined.draws[1].start==12);
    auto caller=call(0x1234abcd,{10,20},15);
    CHECK(caller.skip && caller.draws.size()==2 && caller.draws[0].start==15 && caller.draws[1].start==16);
    CHECK(caller.draws[0].instances==1 && caller.draws[1].instances==1);
    auto conflict=call(0x1234abcd,{30,40},7);
    CHECK(!conflict.skip && !conflict.failed && conflict.draws.empty());
    auto same=call(0x1234abcd,{10,10,20},0);
    CHECK(same.skip && same.draws.size()==3 && same.draws[0].start==0 && same.draws[1].start==1 &&
          same.draws[0].slots.bindings.empty() && same.draws[1].slots.bindings.empty());
    for (int i=0;i<4;++i) {
        vm.present();
        auto query=call(0x99999999,{10});
        CHECK(!query.failed && !query.skip && query.draws.empty());
        CHECK(value("a\\peek")==(!i?0:-1) && value("b\\visits")==i+1);
    }
    CHECK(!call(0x1234abcd,{10,20},0).skip);
    CHECK(!matrices && !vm.stats().skeletonImports && !vm.stats().errors);
    std::cout<<"twoPacks=ok unique=2 originals=2 collision=original hide=ok expired=ok originalCB=ok\n";
}
