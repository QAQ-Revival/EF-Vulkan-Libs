#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)

static View buffer(size_t bytes) {
    View v{std::make_shared<Data>()};
    v.data->bytes=std::make_shared<Bytes>(bytes);
    return v;
}
static float first(const Output &draw,u32 row) {
    auto view=draw.draws.front().slots.get(DrawSlots::VertexViews,0);
    float v{};
    auto data=view.read();
    if (data.size()<(row+1)*16) return -1;
    std::memcpy(&v,data.data()+row*16,sizeof(v));
    return v;
}

int main() {
    auto mods=fs::path("rig-script-case/Mods"),dir=mods/"Model";
    fs::create_directories(dir);
    const auto pack=dir/"ef-vulkan.mod";
    std::ofstream(pack)<<"version=1\nrequires=base-textures,skeleton\nentry=body.ini\n";
    std::ofstream(dir/"body.ini")<<"[TextureOverrideLegacy]\nhash=12340000\nhandling=skip\n";
    const uint16_t reverse[]{1,0};
    std::ofstream(dir/"reverse.buf",std::ios::binary).write(reinterpret_cast<const char *>(reverse),sizeof(reverse));
    std::ofstream(dir/"body.efvk")<<R"(namespace=Model
[NativeSkeletonBody]
bones=2
instances=2
component=0,2,ResourceReverse,identity
[ResourceReverse]
type=Buffer
format=R16_UINT
filename=reverse.buf
[TextureOverrideBody]
hash=12340000
handling=skip
skeleton=NativeSkeletonBody,0,0,first_instance,0,vs-cb2,vs-t0,0.5
vs-t0=ref skeleton.palette
vs-cb2=ref skeleton.config
$current=skeleton.current
$history=skeleton.history
$selected=skeleton.lod
draw=from_caller
[TextureOverrideUnrelated]
hash=12340001
match_index_count=3
vs-t0=ref skeleton.palette
draw=from_caller
[TextureOverrideConstant]
hash=12340002
match_index_count=3
handling=skip
skeleton=NativeSkeletonBody,0,1,0,0,vs-cb3,constant
vs-cb3=ref skeleton.config
drawindexed=3,0,0
)";
    Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==1 && !vm.stats().fallbackPacks && !vm.stats().invalid);
    auto config=buffer(256),matrices=buffer(1561*16);
    const u32 offsets[]={1536,1552};
    std::memcpy(config.write().data()+80,offsets,sizeof(offsets));
    auto put=[&](size_t row,float v){std::memcpy(matrices.write().data()+16*row,&v,sizeof(v));};
    put(1539,8);put(1542,10);put(1555,14);put(1558,16);
    Input in{0x12340000,3,0};
    in.resolve=[&](std::string_view name){return name=="vs-cb2"?config:name=="vs-t0"?matrices:View{};};
    auto one=vm.execute(in);
    CHECK(!one.failed && one.skip && one.draws.size()==1);
    CHECK(first(one,1536)==5 && first(one,1539)==4 && first(one,1542)==8 && first(one,1545)==7);
    auto header=one.draws[0].slots.get(DrawSlots::VertexConstants,2).read();
    u32 selected[2]{};
    CHECK(header.size()==256);
    std::memcpy(selected,header.data()+80,8);
    CHECK(selected[0]==1533 && selected[1]==1539);
    CHECK(!std::memcmp(config.read().data()+80,offsets,sizeof(offsets)));
    CHECK(vm.value("$\\model\\current")==1536 && vm.value("$\\model\\history")==1542);
    put(1542,20);
    auto same=vm.execute(in);
    CHECK(same.draws.size()==1 && first(same,1536)==5 && vm.stats().skeletonReuses==1);
    in.start=1;
    auto two=vm.execute(in);
    CHECK(two.draws.size()==1 && first(two,1548)==10 && first(one,1548)==0);
    CHECK(vm.value("$\\model\\current")==1548 && vm.stats().skeletonImports==2);
    in.start=2;
    auto invalid=vm.execute(in);
    CHECK(invalid.failed && !invalid.skip && invalid.draws.empty());
    in.hash=0x12340001;
    CHECK(vm.execute(in).failed);
    in.hash=0x12340000;in.start=0;
    vm.present();
    auto full=matrices.length;
    matrices.length=1555*16;
    auto shortView=vm.execute(in);
    CHECK(shortView.failed && !shortView.skip && shortView.draws.empty());
    CHECK(shortView.reason.find("history-source-range ib=12340000")!=std::string::npos);
    CHECK(shortView.reason.find("sourceRows=1555")!=std::string::npos);
    CHECK(shortView.reason.find("short=2 prior=0")!=std::string::npos);
    matrices.length=full;
    auto next=vm.execute(in);
    CHECK(next.draws.size()==1 && first(next,1536)==10 && first(one,1536)==5);
    auto constant=buffer(24*16);
    const float constants[]={99,10,2};
    std::memcpy(constant.write().data(),constants,sizeof(constants));
    std::memcpy(constant.write().data()+14*16,constants,4);
    in.hash=0x12340002;
    in.resolve=[&](std::string_view name){return name=="vs-cb3"?constant:View{};};
    vm.present();
    auto imported=vm.execute(in);
    CHECK(!imported.failed && imported.skip && imported.draws.size()==1);
    auto inlineBones=imported.draws[0].slots.get(DrawSlots::VertexConstants,3).read();
    CHECK(inlineBones.size()==160 && !std::memcmp(inlineBones.data(),constant.read().data(),64));
    CHECK(!std::memcmp(inlineBones.data()+64,constant.read().data()+14*16,96));
    in.hash=0x12340000;
    std::ofstream(pack)<<"version=1\nrequires=base-textures\nentry=body.ini\n";
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1 && !vm.stats().nativeEntries && vm.execute(in).skip);
    std::ofstream(pack)<<"version=1\nrequires=base-textures,skeleton\nentry=body.ini\n";
    std::ofstream(dir/"reverse.buf",std::ios::binary).put(0);
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1 && !vm.stats().nativeEntries);
    return 0;
}
