#include "script/scripts.h"
#include <fstream>
#include <iostream>

#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;}} while(0)
using namespace ef;

int main() {
    const std::filesystem::path root="draw-match/Mods";
    std::filesystem::create_directories(root);
    std::ofstream(root/"main.ini")<<R"(namespace=test
[Constants]
global $before=0
global $after=0
global $tex=0
[TextureOverrideActor]
hash=11aa22bb
match_index_count=12
match_first_index=>=3
match_first_vertex=<0
match_instance_count=2
match_first_instance=7
match_vertex_count=0
handling=skip
filter_index=19
$before=$before+1
post $after=$after+1
checktextureoverride=ps-t0
[TextureOverrideMask]
hash=11223344
match_instance_count=2
match_first_instance=!6
$tex=$tex+2
post $tex=$tex+3
[TextureOverrideLarge]
hash=22aa33bb
match_index_count=>12
match_first_instance=>= 2147483648
match_instance_count=<=3
match_first_index=!=5
match_first_vertex=-1
handling=skip
[TextureOverrideOther]
hash=33aa44bb
match_index_count=<10
match_vertex_count=3
handling=skip
draw=from_caller
drawinstanced=vertex_count,instance_count,first_vertex,first_instance
)";
    Scripts vm;
    vm.load(root);
    CHECK(!vm.stats().invalid);
    Input input{0x11aa22bb,12,3,2,7};
    input.base=-2;
    input.imageHashes[0]=0x11223344;
    const auto draw=input.arguments();
    CHECK(vm.wants_draw(draw) && vm.interested(input.hash,draw) && vm.filter(input.hash,draw)==19);
    CHECK(vm.execute(input).skip && vm.value("$\\test\\before")==1 && vm.value("$\\test\\after")==1);
    CHECK(vm.value("$\\test\\tex")==5);
    for (auto rejected:{DrawArgs{12,2,-2,2,7},DrawArgs{12,3,0,2,7},DrawArgs{12,3,-2,3,7},
                        DrawArgs{12,3,-2,2,6},DrawArgs{12,3,-2,2,7,4}}) {
        CHECK(!vm.wants_draw(rejected) && !vm.interested(input.hash,rejected) && !vm.filter(input.hash,rejected));
    }
    input.start=8;
    CHECK(!vm.execute(input).matched && vm.value("$\\test\\after")==1);
    DrawArgs large{13,6,-1,3,0x80000000u};
    CHECK(vm.wants_draw(large) && vm.interested(0x22aa33bb,large));
    large.first=5;CHECK(!vm.wants_draw(large));
    large.first=6;large.instances=4;CHECK(!vm.wants_draw(large));
    CHECK(!vm.wants_draw(9,0,0));
    Input vertex{0x33aa44bb,0,0,2,11};
    vertex.vertices=3;
    vertex.base=5;
    CHECK(vm.stats().vertexSelectors==1 && vm.wants_draw(vertex.arguments()));
    auto emitted=vm.execute(vertex);
    CHECK(emitted.skip && !emitted.failed && emitted.draws.size()==2);
    for (const auto &packet:emitted.draws) {
        CHECK(packet.nonIndexed && packet.draw.count==3 && packet.draw.first==5);
        CHECK(packet.instances==2 && packet.start==11);
    }
    std::ofstream(root/"main.ini")<<R"([TextureOverrideAuto]
hash=11aa22bb
match_index_count=12
if draw_type == 6
    handling=skip
    draw=auto
    draw=from_caller
endif
)";
    vm.load(root);
    unsigned reads=0;
    auto stream=std::make_shared<Data>();
    stream->stride=12;
    stream->mapped=[&]{++reads;return std::span<const unsigned char>{};};
    input.resolve=[&](std::string_view slot){return slot=="vb0"?View{stream,48,95,0}:View{};};
    CHECK(!vm.execute(input).skip);
    input.indirect=true;
    auto automatic=vm.execute(input);
    CHECK(!reads && automatic.skip && !automatic.failed && automatic.draws.size()==2);
    auto &first=automatic.draws[0],&second=automatic.draws[1];
    CHECK(first.nonIndexed && first.draw.count==7 && !first.draw.first && first.instances==1 && !first.start);
    CHECK(!second.nonIndexed && second.draw.count==12 && second.draw.first==3 && second.draw.base==-2);
    CHECK(second.instances==2 && second.start==8);
    stream->stride=0;
    auto invalid=vm.execute(input);
    CHECK(invalid.failed && !invalid.skip && invalid.draws.empty() && !reads);
    const auto native=root.parent_path()/"Native";
    std::filesystem::create_directories(native);
    std::ofstream(native/"ef-vulkan.mod")<<"version=1\nrequires=base-textures\nentry=body.ini\n";
    std::ofstream(native/"body.efvk")<<R"([TextureOverrideBody]
hash=11aa22bb
match_index_count=12
if draw_type == 4 && source_draw_type == 6
    handling=skip
endif
)";
    std::filesystem::create_directories(native/"shared"/"child");
    std::ofstream(native/"shared"/"helper.ini")<<R"([TextureOverrideHelper]
hash=22aa22bb
match_index_count=12
if draw_type == 4 && source_draw_type == 6
    handling=skip
endif
)";
    std::ofstream(native/"shared"/"child"/"ef-vulkan.mod")<<"version=1\nrequires=base-textures\nentry=missing.ini\n";
    std::ofstream(native/"shared"/"child"/"legacy.ini")<<R"([TextureOverrideFallback]
hash=33aa22bb
match_index_count=12
if draw_type == 6
    handling=skip
endif
)";
    vm.load(native);
    CHECK(vm.stats().nativeEntries==1 && !vm.stats().invalid && vm.execute(input).skip);
    CHECK(vm.stats().fallbackPacks==1);
    input.hash=0x22aa22bb;
    CHECK(vm.execute(input).skip);
    input.hash=0x33aa22bb;
    CHECK(vm.execute(input).skip);
    input.indirect=false;
    CHECK(!vm.execute(input).skip);
    std::ofstream(root/"main.ini")<<"[TextureOverrideBroken]\nhash=11aa22bb\nmatch_index_count=>bad\nhandling=skip\n";
    vm.load(root);
    CHECK(vm.stats().invalid==1 && !vm.wants_draw(draw) && !vm.interested(input.hash,draw));
}
