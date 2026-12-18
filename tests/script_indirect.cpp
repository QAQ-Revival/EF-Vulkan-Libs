#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}}while(0)

int main() {
    const auto dir=std::filesystem::path("script-indirect-case/Mods");
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"entry.ini")<<R"ini(namespace=Args
[ResourceCommands]
type=Buffer
format=R32_UINT
data=99 6 2 4 0xfffffffd 16777217 3 5 7 9 2 3 4 0 0 0 0 0
[ResourceScratch]
type=RWBuffer
format=R32_UINT
array=5
[ResourceAlias]
[TextureOverrideCommands]
hash=1234abcd
match_index_count=9
handling=skip
$done=1
if first_instance==0
    drawindexedinstancedindirect=ResourceCommands,4+first_index
    drawinstancedindirect=ResourceCommands,24
    run=CustomShaderCompute
    drawindexedinstancedindirect=ResourceScratch,0
elif first_instance==1
    drawindexedinstancedindirect=ResourceCommands,52
    drawinstancedindirect=ResourceCommands,52
    run=CustomShaderZero
elif first_instance==2
    ResourceAlias=ref ResourceCommands->Region(24,40)
    drawinstancedindirect=ResourceAlias,0
elif first_instance==3
    drawindexedinstancedindirect=vs-cb[2],0
elif first_instance==4
    drawindexed=3,0,0
    drawinstancedindirect=ResourceCommands,6
elif first_instance==5
    drawindexedinstancedindirect=ResourceCommands,56
elif first_instance==6
    run=CustomShaderTooMany
elif first_instance==7
    vb2=ref ResourceCommands
    drawinstancedindirect=vb[2],24
else
    drawinstancedindirect=ResourceAlias,0
endif
[CustomShaderCompute]
cs=groups.hlsl
cs-u0=ref ResourceScratch
dispatchindirect=ResourceCommands,40
cs-u0=null
[CustomShaderZero]
cs=groups.hlsl
dispatchindirect=ResourceCommands,52
[CustomShaderTooMany]
cs=groups.hlsl
dispatchindirect=ResourceCommands,16
[Present]
run=CustomShaderOverlay
[CustomShaderOverlay]
vs=overlay.hlsl
ps=overlay.hlsl
drawinstancedindirect=ResourceCommands,24
)ini";
    Scripts vm;
    u32 dispatches=0;
    vm.set_dispatch([&](const auto &,Compute &cs){
        ++dispatches;
        if (cs.groups!=std::array<u32,3>{2,3,4}) return false;
        const u32 command[]={12,1,0,0,19};
        auto bytes=cs.uav[0].write();
        if (bytes.size()!=sizeof(command)) return false;
        std::memcpy(bytes.data(),command,sizeof(command));
        return true;
    });
    vm.load(dir);
    CHECK(!vm.stats().invalid && vm.compute_files().size()==1);
    Input in{0x1234abcd,9};
    auto draw=[&](u32 start) {in.start=start;return vm.execute(in);};
    const auto all=draw(0);
    CHECK(all.skip && !all.failed && all.draws.size()==3 && dispatches==1);
    const auto &indexed=all.draws[0],&plain=all.draws[1],&written=all.draws[2];
    CHECK(!indexed.nonIndexed && indexed.draw.count==6 && indexed.draw.first==4 && indexed.draw.base==-3);
    CHECK(indexed.instances==2 && indexed.start==16777217);
    CHECK(plain.nonIndexed && plain.draw.count==3 && plain.draw.first==7 && plain.instances==5 && plain.start==9);
    CHECK(written.draw.count==12 && written.start==19);
    const auto zero=draw(1);
    CHECK(zero.skip && !zero.failed && zero.draws.empty() && dispatches==1);
    CHECK(draw(2).draws.at(0).start==9);
    CHECK(draw(7).draws.at(0).start==9);
    vm.present();
    CHECK(vm.overlay().size()==1);
    const auto &quad=vm.overlay().front();
    CHECK(quad.count==3 && quad.start==7 && quad.instances==5 && quad.firstInstance==9);
    vm.load(dir);
    std::array<u32,5> args{8,1,2,3,4};
    auto buffer=std::make_shared<Data>();
    buffer->bufferSerial=8;
    buffer->mapped=[&]{return std::span(reinterpret_cast<const unsigned char *>(args.data()),sizeof(args));};
    in.resolve=[&](auto name)->View {
        return name=="vs-cb2"?View{buffer,0,sizeof(args),34}:View{};
    };
    for (u32 mode:{3,4,5,6}) {
        auto failed=draw(mode);
        CHECK(failed.failed && !failed.skip && failed.draws.empty() && vm.value("$\\args\\done")==0);
    }
    buffer->argumentSource=true;
    CHECK(draw(3).draws.at(0).draw.count==8 && dispatches==1);
    args[0]=16;
    CHECK(draw(3).draws.at(0).draw.count==16);
    args[1]=2;args[4]=UINT32_MAX;
    CHECK(draw(3).failed);
    buffer->mapped=[](){return std::span<const unsigned char>{};};
    CHECK(draw(3).failed);
    std::cout<<"Script indirect: signed base, exact instance, compute result, Present and rollback passed\n";
}
