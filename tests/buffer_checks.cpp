#include "script/scripts.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;}}while(0)

int main() {
    const auto dir=std::filesystem::path("buffer-check-case/Mods");
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"case.ini").close();
    std::ofstream(dir/"bad.ini").close();
    std::ofstream(dir/"a.ini")<<R"ini([ShaderRegexOnlyIndex]
shader_model=vs_5_0
if draw_type == 4
    checktextureoverride=ib
endif
)ini";
    Scripts vm;
    vm.load(dir);
    CHECK(vm.pipeline_predicates().empty());
    std::ofstream(dir/"case.ini")<<R"ini(namespace=CheckBuffers
[ResourceRows]
type=StructuredBuffer
stride=16
array=4
[ResourceRef]
[ResourceCopy]
[ResourceOther]
type=Buffer
format=R32_UINT
array=2
[ResourceColor]
type=Texture2D
width=64
height=16
[TextureOverrideEarly]
match_type=D3D11_RESOURCE_DIMENSION_BUFFER
match_stride=16
match_byte_width=>=64
match_index_count=3
match_priority=-2
filter_index=10
$before=$before*10+1
post $after=$after*10+1
[TextureOverrideRows]
match_byte_width=64
match_stride=16
filter_index=12
$before=$before*10+2
post $after=$after*10+2
$initial=this
$window=this->size
if first_instance==5
    pre checktextureoverride=ResourceOther
    this=ref ResourceOther
endif
[TextureOverrideSmall]
match_stride=4
match_byte_width=8
$small=$small+1
[TextureOverrideCopy]
match_type=buffer
match_byte_width=32
$copies=$copies+1
filter_index=19
[TextureOverrideEntry]
hash=aa123456
match_index_count=3
handling=skip
$before=0
$after=0
$copies=0
$small=0
if first_instance==0
    ResourceRef=ref ResourceRows->Region(16,32)
    ResourceCopy=copy ResourceRows->Region(16,32)
    $ref=ResourceRef
    $copy=ResourceCopy
    pre checktextureoverride=ResourceRef
    pre checktextureoverride=ResourceCopy
    pre checktextureoverride=ResourceColor
elif first_instance==1
    pre checktextureoverride=vs-cb[1:2]
elif first_instance==2
    pre checktextureoverride=ib
elif first_instance==3
    pre checktextureoverride=vb[0:1]
elif first_instance==4
    pre checktextureoverride=ps-t1
else
    vs-t3=ref ResourceRows
    pre checktextureoverride=vs-t[3]
endif
drawindexed=3,0,0
)ini";
    vm.load(dir);
    CHECK(!vm.stats().invalid && vm.pipeline_predicates().size()==1);
    auto data=std::make_shared<Data>();
    data->stride=16;data->bufferSerial=8;data->bufferBytes=64;
    data->bindingOffset=16;data->bindingLength=32;
    int reads=0;
    data->mapped=[&]{++reads;return std::span<const unsigned char>{};};
    Input in{0xaa123456,3};
    in.resolve=[&](std::string_view name)->View {
        if (name=="vs-cb2" || name=="vb1" || name=="ib" || name=="ps-t1") return {data,0,32,1};
        return {};
    };
    auto get=[&](std::string name){return vm.value("$\\checkbuffers\\"+name);};
    auto draw=[&](u32 start){in.start=start;return vm.execute(in);};
    CHECK(vm.filter(0,in.arguments(),0,data.get())==12 && !vm.interested(0,3,0));
    for (u32 mode=0;mode<=5;++mode) {
        auto output=draw(mode);
        CHECK(!output.failed && output.skip && output.draws.size()==1);
        CHECK(get("before")==12 && get("after")==12 && get("initial")==12 && get("window")==float(mode==5?64:32));
        CHECK(get("copies")==float(mode==0) && get("small")==float(mode==5));
        if (mode==0) CHECK(get("ref")==12 && get("copy")==19);
        if (mode==5) CHECK(output.draws[0].slots.get(DrawSlots::VertexViews,3).size()==8);
    }
    auto unselected=in;
    unselected.hash=0;
    unselected.start=0;
    unselected.shaderCommands={&vm.pipeline_predicates()[0].commands,1};
    CHECK(!vm.execute(unselected).failed && get("before")==1212 && get("after")==1212);
    CHECK(reads==0);
    data->bufferBytes=0;
    CHECK(!draw(1).failed && !get("before") && !get("copies") && reads==0);
    data->stride=0;data->bufferBytes=64;
    CHECK(!draw(3).failed && !get("before") && reads==0);
    std::ofstream(dir/"bad.ini")<<R"ini([TextureOverrideConflict]
match_type=Texture2D
match_byte_width=64
handling=skip
[TextureOverrideMixed]
hash=12345678
match_stride=8
handling=skip
)ini";
    vm.load(dir);
    CHECK(vm.stats().invalid==2 && !vm.interested(0x12345678,3,0));
    std::cout<<"Buffer checks: window vs allocation, nested this, priority, unknown size and stride passed\n";
}
