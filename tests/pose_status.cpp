#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}} while (0)

int main() {
    namespace fs=std::filesystem;
    const auto root=fs::path("pose-status-case/Mods");
    fs::create_directories(root);
    auto load=[&](bool status) {
        std::ofstream(root/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,spatial-identity"
            <<(status?",pose-status":"")<<"\nentry=body.ini\n";
    };
    std::ofstream(root/"body.efvk")<<R"(namespace=Test
[NativeSkeletonBody]
bones=2
instances=2
identify=1,0.125,3,1,255
component=0,1,identity,identity
component=1,1,identity
[NativeSkeletonExplicit]
bones=1
instances=1
component=0,1,identity
[TextureOverrideUnresolved]
hash=12345673
skeleton.observe=NativeSkeletonExplicit,0,0,-1,0,vs-cb2,vs-t0
$slot=skeleton.slot
$mask=skeleton.pose_mask
[TextureOverrideHidden]
hash=12345671
match_index_count=3
skeleton.observe=NativeSkeletonBody,0,first_instance,auto,0,vs-cb2,vs-t0
$slot=skeleton.slot
$mask=skeleton.pose_mask
$cur=skeleton.current_lod
$prev=skeleton.history_lod
[TextureOverrideVisible]
hash=12345672
match_index_count=3
handling=skip
skeleton=NativeSkeletonBody,1,0,auto,0,vs-cb2,vs-t0
$other=skeleton.pose_mask(0)
$winning=skeleton.current_lod(0)
$motion=skeleton.history_lod(0)
vs-t0=ref skeleton.palette
vs-cb2=ref skeleton.config
draw=from_caller
)";
    Scripts vm;
    load(false);vm.load(root);
    CHECK(vm.stats().fallbackPacks==1);
    load(true);vm.load(root);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().features.poseStatus && !vm.stats().invalid);
    auto buffer=[](size_t n) {
        View v{std::make_shared<Data>()};
        v.data->stride=16;v.data->bytes=std::make_shared<Bytes>(n);
        return v;
    };
    auto cfg=buffer(512),mat=buffer(1560*16);
    auto put=[](View &v,size_t byte,auto x){std::memcpy(v.write().data()+byte,&x,sizeof(x));};
    auto get=[](const View &v,u32 row) {float value;std::memcpy(&value,v.read().data()+16*row,4);return value;};
    put(cfg,48,8.f);
    put(cfg,80,1536u);
    put(mat,1539*16,11.f);
    put(mat,1555*16,37.f);
    unsigned reads=0;
    Input input{0x12345671,3};
    input.resolve=[&](std::string_view slot) {
        if (slot=="vs-t0") {++reads;return mat;}
        return slot=="vs-cb2"?cfg:View{};
    };
    auto value=[&](std::string name){return vm.value("$\\test\\"+name);};
    auto hidden=[&]{
        auto draw=vm.execute(input);
        return draw.skip && !draw.failed && draw.draws.empty();
    };
    CHECK(hidden() && value("slot")==-1 && !value("mask") && !reads);
    input.hash=0x12345673;
    CHECK(hidden() && value("slot")==-1 && !value("mask") && !reads);
    input.hash=0x12345671;
    vm.present();
    CHECK(hidden() && value("slot")==0 && value("mask")==1);
    CHECK(value("cur")==0 && value("prev")==-1);
    put(mat,1539*16,80.f);
    put(cfg,84,1552u);
    input.start=1;
    CHECK(hidden() && value("mask")==3 && value("cur")==0 && value("prev")==1);
    input.start=0;
    input.hash=0x12345672;
    auto visible=vm.execute(input);
    CHECK(!visible.failed && visible.skip && visible.draws.size()==1);
    CHECK(value("other")==3 && value("winning")==0 && value("motion")==1);
    auto snapshot=visible.draws[0].slots.get(DrawSlots::VertexViews,0);
    CHECK(get(snapshot,1536)==11 && get(snapshot,1542)==37);
    vm.present();
    CHECK(!vm.execute(input).failed && !value("other") && value("winning")==-1 && value("motion")==-1);
    CHECK(get(snapshot,1536)==11 && !vm.stats().errors);
    // A pair with the same root cannot inherit the previous selection.
    input.hash=0x12345671;
    input.instances=2;
    put(cfg,304,8.f);
    CHECK(hidden() && value("slot")==-1 && !value("mask"));
}
