#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": " #x "\n";return 1;}}while(0)

int main() {
    namespace fs=std::filesystem;
    const fs::path dir="identity-components/Mods";
    fs::create_directories(dir);
    Scripts vm;
    auto load=[&](const char *extra,int threshold=3,bool capability=true) {
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity,identity-only"
            <<(capability?",identity-components":"")<<"\nentry=body.ini\n";
        std::ofstream out(dir/"body.efvk");
        out<<"namespace=Fixture\n[NativeSkeletonRig]\nbones=6\ninstances=2\n"<<extra;
        if (threshold) out<<"identify="<<threshold<<",0.125,3,1,255\n";
        for (int i=0;i<6;++i) out<<"component="<<i<<",1,identity\n";
        for (int i:{0,1,2,6,7,8}) {
            out<<"[TextureOverridePart"<<i<<"]\nhash=1111111"<<i<<"\nmatch_index_count=9\nhandling=skip\n";
            for (int actor:{0,1}) {
                out<<"skeleton=NativeSkeletonRig,"<<i<<",first_instance,auto,"<<actor<<",vs-cb2,identify\n"
                   <<"$slot"<<actor<<"=skeleton.slot\ndrawindexed=3,"<<actor*3<<",0\n";
            }
        }
        out<<"[TextureOverrideInvalidImport]\nhash=22222222\nhandling=skip\n"
              "skeleton=NativeSkeletonRig,6,0,auto,0,vs-cb2,vs-t0\ndrawindexed=3,0,0\n";
        out.close();
        vm.load(dir);
        return vm.stats().nativeEntries==1 && !vm.stats().fallbackPacks;
    };
    constexpr auto extra="identity_component=6,4\nidentity_component=7,4\n";
    CHECK(!load(extra,3,false));
    CHECK(!load(extra,0));
    CHECK(!load(extra,9));
    CHECK(!load("identity_component=5,4\n"));
    CHECK(!load("identity_component=7,1\nidentity_component=7,2\n"));
    CHECK(!load("identity_component=16,1\n"));
    CHECK(!load("identity_component=6,0\n"));
    CHECK(load(extra,8)); // six palette parts plus two independent evidence bits
    CHECK(load(extra));
    CHECK(vm.stats().features.identityComponents);
    View config{std::make_shared<Data>()};
    config.data->bytes=std::make_shared<Bytes>(512);
    auto position=[&](float a,float b) {
        auto bytes=config.write();
        std::memcpy(bytes.data()+48,&a,4);
        std::memcpy(bytes.data()+304,&b,4);
    };
    bool matrices=false;
    Input in{0,9,0,2};
    in.resolve=[&](std::string_view key) {
        if (key=="vs-t0") matrices=true;
        return key=="vs-cb2"?config:View{};
    };
    auto draw=[&](u32 part,u32 lod=0) {
        in.hash=0x11111110+part;in.start=lod;
        return vm.execute(in);
    };
    auto original=[](const Output &o){return !o.failed && !o.skip && o.draws.empty();};
    position(10,20);
    CHECK(original(draw(0)) && original(draw(1)) && original(draw(2)));
    vm.present();
    position(20,10);
    for (auto part:{6,7}) {
        const auto pair=draw(part,3);
        CHECK(!pair.failed && pair.skip && pair.draws.size()==2);
        CHECK(vm.value("$\\fixture\\slot0")==1 && vm.value("$\\fixture\\slot1")==0);
    }
    CHECK(original(draw(6,4)) && original(draw(8)));
    in.hash=0x22222222;in.start=0;
    CHECK(original(vm.execute(in)) && !matrices && !vm.stats().skeletonImports);
    position(20,20);
    CHECK(original(draw(6)) && vm.stats().identityAmbiguous);
    CHECK(load(extra));
    position(10,20);
    CHECK(original(draw(0)) && original(draw(6)));
    vm.present();
    CHECK(original(draw(6,3))); // switching LOD cannot count a second time
    CHECK(draw(7).draws.size()==2);
    position(10,30);
    CHECK(original(draw(7)));
    CHECK(!matrices && !vm.stats().errors && !vm.stats().skeletonFallbacks);
    std::cout<<"paired=2 order=1,0 independent=1 invalidLOD=original conflict=original matrices=0\n";
}
