#include "script/scripts.h"
#include <fstream>
#include <iostream>
#include <cstring>
using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": " #x "\n";return 1;}}while(0)

int main() {
    namespace fs=std::filesystem;
    const auto mods=fs::path("lookup-case/Mods");
    fs::create_directories(mods);
    auto write=[&](const char *cap,const char *mode) {
        std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity"<<cap<<"\nentry=rig.ini\n";
        std::ofstream(mods/"rig.efvk")<<R"(namespace=Test
[NativeSkeletonBody]
bones=2
instances=2
identify=1,0.125,3,1,255
component=0,1,identity
component=1,1,identity
[TextureOverrideRigid]
hash=12345678
handling=skip
if first_instance
    skeleton=NativeSkeletonBody,0,0,auto,0,vs-cb2,vs-t0
endif
skeleton=NativeSkeletonBody,1,0,)"<<mode<<R"(,0,vs-cb2,identify
$first=skeleton.slot
if first_instance==1
    vs-t0=ref skeleton.palette
elif first_instance==2
    $row=skeleton.current
endif
drawindexed=3,0,0
skeleton=NativeSkeletonBody,1,0,auto,1,vs-cb2,identify
$second=skeleton.slot
drawindexed=3,3,0
[TextureOverrideProbe]
hash=12345679
match_index_count=3
$row=skeleton.slot
)";
    };
    Scripts vm;
    write("","auto");vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    write(",identity-only","0");vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    write(",identity-only","auto");vm.load(mods);
    CHECK(!vm.stats().fallbackPacks && vm.stats().features.identityOnly);
    auto make=[](size_t size) {
        View v{std::make_shared<Data>()};
        v.data->bytes=std::make_shared<Bytes>(size);
        return v;
    };
    auto config=make(512),poses=make(1700*16);
    auto setup=[&](float x,float y) {
        std::memcpy(config.write().data()+48,&x,4);
        std::memcpy(config.write().data()+304,&y,4);
        const u32 offsets[]={1536,1552};
        std::memcpy(config.write().data()+80,offsets,8);
    };
    Input in{0x12345678,3,0,2};
    bool matrixAccess=false;
    in.resolve=[&](std::string_view key) {
        if(key=="vs-t0") {matrixAccess=true;return poses;}
        return key=="vs-cb2"?config:View{};
    };
    setup(10,20);
    CHECK(!vm.execute(in).skip);
    vm.present();
    setup(20,10);
    auto known=vm.execute(in);
    CHECK(!known.failed && known.skip && known.draws.size()==2 && !matrixAccess);
    CHECK(vm.value("$\\test\\first")==1 && vm.value("$\\test\\second")==0);
    CHECK(!vm.stats().skeletonImports && !vm.stats().skeletonFallbacks);
    in.hash=0x12345679;
    CHECK(vm.execute(in).failed);
    in.hash=0x12345678;
    for (u32 attempt:{1u,2u}) {
        in.start=attempt;
        auto stale=vm.execute(in);
        CHECK(matrixAccess && stale.failed && !stale.skip && stale.draws.empty());
        CHECK(!vm.stats().skeletonFallbacks);
    }
    in.start=0;
    setup(20,20);
    auto ambiguous=vm.execute(in);
    CHECK(!ambiguous.skip && !ambiguous.failed && ambiguous.draws.empty());
}
