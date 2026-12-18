#include "script/scripts.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<"\n"<<vm.diagnostics(4);return 1;}}while(0)

int main() {
    const auto root=std::filesystem::path("checked-textures/Mods");
    std::filesystem::create_directories(root);
    std::ofstream(root/"test.ini")<<R"ini(namespace=Slots
[Constants]
global $trace=0
global $nested=0
global $after=0
global $passes=0
[ResourceRed]
type=Texture2D
format=R8_UNORM
width=5
height=1
[ResourceGreen]
type=Texture2D
format=R8_UNORM
width=9
height=1
[PoolRing]
pool_size=2
[TextureOverrideTop]
hash=11110001
match_index_count=3
handling=skip
pre checktextureoverride=vs-t[0:1]
drawindexed=3,0,0
[TextureOverrideFormat]
match_format=DXGI_FORMAT_R8G8B8A8_UNORM
match_type=Texture2D
match_width=>=64
match_height=1
match_mips=1
filter_index=20
match_priority=-1
$trace=$trace*10+1
post $after=$after*10+1
[TextureOverrideFirst]
hash=22220002
match_index_count=3
match_format=R8G8B8A8_UNORM
$trace=$trace*10+2
pre checktextureoverride=ps-t3
if this->width==64
    $nested=$nested+1
    this=ref ResourceRed
endif
post $after=$after*10+2
[TextureOverrideSecond]
hash=33330003
match_first_instance=7
$trace=$trace*10+3
this=ref ResourceGreen
post $after=$after*10+3
[TextureOverrideMiss]
hash=22220002
match_format=BC5_UNORM
$trace=100000
[TextureOverrideOtherSize]
match_format=R8G8B8A8_UNORM
match_width=<64
filter_index=21
$trace=200000
[TextureOverrideSeed]
hash=11110002
match_index_count=3
PoolRing[0:1]=ref vs-t[0:1]
[TextureOverrideCheck]
hash=11110003
match_index_count=3
pre checktextureoverride=PoolRing[-1:0]
if first_index==1
    run=CommandListMissing
endif
[TextureOverrideInspect]
hash=11110004
match_index_count=3
ps-t[4:5]=ref PoolRing[0:1]
drawindexed=3,0,0
[TextureOverrideSingle]
hash=11110005
match_index_count=3
local $slot=1
pre checktextureoverride=vs-t[$slot]
pre checktextureoverride=vs-t[128]
pre checktextureoverride=ps-t[3:1]
pre checktextureoverride=PoolRing[0]
cs-t7=ref vs-t1
pre checktextureoverride=cs-t7
drawindexed=3,0,0
[TextureOverridePhase]
hash=11110006
match_index_count=3
checktextureoverride=vs-t2
[TextureOverridePhaseMark]
hash=44440004
match_index_count=3
$passes=$passes*10+1
post $passes=$passes*10+2
)ini";
    Scripts vm;
    vm.load(root);
    CHECK(vm.stats().invalid==0);
    auto make=[](u32 hash,u32 width,std::string format) {
        auto image=std::make_shared<Data>();
        image->image=true;image->imageHash=hash;image->format=std::move(format);
        image->width=width;image->height=1;
        return image;
    };
    auto a=make(0x22220002,64,"dxgi28"),b=make(0x33330003,32,"dxgi83"),c=make(0x44440004,16,"dxgi83");
    Input in{0x11110001,3,0,1,7};
    in.imageHashes[3]=b->imageHash;
    in.resolve=[&](std::string_view slot)->View {
        if (slot=="vs-t0") return {a,0,0,64};
        if (slot=="vs-t1") return {b,0,0,65};
        if (slot=="vs-t2") return {c,0,0,66};
        if (slot=="ps-t3") return {b,0,0,195};
        return {};
    };
    auto get=[&](std::string key){return vm.value("$\\slots\\"+key);};
    auto run=[&](u32 hash){in.hash=hash;return vm.execute(in);};
    CHECK(vm.filter(0,in.arguments(),28,a.get())==20 && vm.filter(0,in.arguments(),28,b.get())==21);
    CHECK(vm.filter(0,in.arguments(),28)==0 && vm.filter(0,in.arguments(),83,b.get())==0);
    auto out=run(0x11110001);
    CHECK(!out.failed && out.skip && out.draws.size()==1);
    CHECK(get("trace")==1233 && get("after")==3123 && get("nested")==1);
    const auto &slots=out.draws[0].slots;
    CHECK(slots.get(DrawSlots::VertexViews,0).data->width==5);
    CHECK(slots.get(DrawSlots::VertexViews,1).data->width==9);
    CHECK(slots.get(DrawSlots::PixelViews,3).data->width==9);
    CHECK(!run(0x11110002).failed);
    in.first=1;
    CHECK(run(0x11110003).failed && get("trace")==1233 && get("nested")==1);
    in.first=0;
    auto before=run(0x11110004);
    CHECK(before.draws.size()==1 && before.draws[0].slots.get(DrawSlots::PixelViews,4).data->width==64);
    CHECK(before.draws[0].slots.get(DrawSlots::PixelViews,5).data->width==32);
    CHECK(!run(0x11110003).failed);
    auto after=run(0x11110004);
    CHECK(after.draws.size()==1 && after.draws[0].slots.get(DrawSlots::PixelViews,4).data->width==5);
    CHECK(after.draws[0].slots.get(DrawSlots::PixelViews,5).data->width==9);
    CHECK(!run(0x11110006).failed && get("passes")==12);
    auto one=run(0x11110005);
    CHECK(!one.failed && one.draws.size()==1 && one.draws[0].slots.get(DrawSlots::VertexViews,1).data->width==9);
    std::ofstream(root/"test.ini")<<R"ini([TextureOverrideRejected]
match_format=R8G8B8A8_UNORM
match_width=bad
filter_index=400
handling=skip
[TextureOverrideUnknown]
match_format=R8G8B8A8_UNORM
match_unknown=1
filter_index=401
handling=skip
[TextureOverrideInvalidHash]
match_format=R8G8B8A8_UNORM
hash=bad
filter_index=402
handling=skip
)ini";
    vm.load(root);
    CHECK(vm.stats().invalid==2 && vm.filter(0,in.arguments(),28,a.get())==0 && !vm.wants_draw(in.arguments()));
    // A callback can be restored before the inherited post phase. Only
    // the checks in the restored list are live, not its pose import branch.
    const auto linked=root.parent_path()/"Linked";
    std::filesystem::create_directories(linked);
    std::ofstream(linked/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,pose-status\nentry=body.ini\n";
    std::ofstream(linked/"body.efvk")<<R"ini(namespace=Slots
[Constants]
global $passes=0
global $never=0
[TextureOverrideRoute]
hash=11110008
match_index_count=3
CommandListActive=ref CommandListBefore
run=CommandListActive
CommandListActive=ref CommandListRestored
[CommandListBefore]
$passes=$passes*10+1
[CommandListRestored]
if skeleton.pose_mask == 3
    $never=1
elif skeleton.current_lod == 1
    $never=2
else
    $never=3
endif
if first_instance == 7
    checktextureoverride=vs-t2
endif
[TextureOverrideCheck]
hash=44440004
match_index_count=3
post $passes=$passes*10+2
)ini";
    vm.load(linked);
    CHECK(vm.stats().nativeEntries==1 && !vm.stats().invalid);
    CHECK(!run(0x11110008).failed && get("passes")==12 && get("never")==0);
    in.start=9;
    CHECK(!run(0x11110008).failed && get("passes")==121);
    std::cout<<"Stage-local this, nested return, priorities, ranges, phases and pool rollback passed\n";
}
