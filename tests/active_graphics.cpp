#include "script/scripts.h"
#include <algorithm>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}}while(0)

int main() {
    const auto root=std::filesystem::path("active-graphics-case/Mods");
    std::filesystem::create_directories(root);
    std::ofstream(root/"test.ini")<<R"ini(namespace=Targets
[Constants]
global $accepted=0
global $restored=0
[TextureOverrideSource]
hash=4ec61207
match_index_count=6
handling=skip
$accepted=$accepted+1
if first_instance != 1
    ResourceColor=ref o0
    ResourceNormal=ref o1
    ResourceDepth=ref od
endif
if first_instance == 2
    run=CustomShaderSingle
elif first_instance == 3
    ps-t10=ref ResourceAlias
    run=CustomShaderAll
elif first_instance == 4
    ResourceColor=copy_desc o0
    run=CustomShaderAll
elif first_instance == 5
    ResourceColor=ref o1
    run=CustomShaderAll
elif first_instance == 6
    ps-t10=ref ResourceColor
    run=CustomShaderAll
elif first_instance == 7
    ps-t10=ref ResourceNormal
    run=CustomShaderSingle
else
    run=CustomShaderAll
endif
if o0 !== null && o1 !== null && od !== null
    $restored=$restored+1
endif
draw=from_caller

[ResourceColor]
[ResourceNormal]
[ResourceDepth]
[ResourceAlias]
filename=unrelated.dds
[CustomShaderAll]
run=BuiltInCommandListUnbindAllRenderTargets
od=ref ResourceDepth
o1=ref ResourceNormal
o0=set_viewport ref ResourceColor
draw=from_caller

[CustomShaderSingle]
run=BuiltInCommandListUnbindAllRenderTargets
o0=ref ResourceColor
o1=null
od=null
if o0 !== null && o1 === null && od === null
    drawindexed=3,0,0
endif
)ini";
    Scripts vm;
    vm.load(root);
    CHECK(!vm.stats().invalid);
    Input in{0x4ec61207,6};
    in.knownTargets=in.fullTargetViewport=true;
    in.outputs=3;in.depth=true;in.targetWidth=32;in.targetHeight=24;
    uint64_t serial=5;
    in.resolve=[&](std::string_view name)->View {
        if (name!="o0" && name!="o1" && name!="od") return {};
        const int slot=name=="o0"?0:name=="o1"?1:8;
        auto d=std::make_shared<Data>();
        d->image=true;d->width=32;d->height=24;
        d->format=slot==8?"dxgi40":"dxgi28";
        d->imageViewSerial=serial+slot;
        d->identify_game_view(14+slot);
        return {d,0,0,int16_t(400+slot)};
    };
    auto run=[&](u32 start){in.start=start;return vm.execute(in);};
    auto check=[&](u32 n){return vm.value("$\\targets\\accepted")==n && vm.value("$\\targets\\restored")==n;};
    auto kept=[](const auto &out){return out.matched && !out.failed && !out.skip && out.draws.empty();};
    auto all=run(0);
    CHECK(all.skip && all.draws.size()==2 && !all.draws[0].graphics && !all.draws[1].graphics && check(1));
    CHECK(run(1).draws.size()==2 && check(2));
    // A re-created view with the same size, format and image is not the saved view.
    ++serial;
    CHECK(kept(run(1)) && check(2));
    in.fullTargetViewport=false;
    CHECK(kept(run(0)) && check(2));
    in.fullTargetViewport=true;
    auto single=run(2);
    CHECK(single.skip && single.draws.size()==2 && single.draws[0].graphics && !single.draws[1].graphics && check(3));
    auto pass=single.draws[0].graphics;
    auto contains=[&](const char *key,const char *value) {
        return std::find(pass->states.begin(),pass->states.end(),std::pair{std::string(key),std::string(value)})!=pass->states.end();
    };
    CHECK(!pass->redirected && contains("mask[1]","0") && contains("depth_enable","false") &&
          contains("stencil_enable","false") && contains("depth_write_mask","zero"));
    CHECK(run(2).draws[0].graphics==pass && check(4));
    CHECK(run(3).draws.size()==2 && check(5));
    for (u32 n:{4u,5u,6u,7u}) CHECK(kept(run(n)) && check(5));
    in.knownTargets=false;
    CHECK(kept(run(0)) && check(5));
    std::cout<<"Same attachment restore, output masks, stale view, feedback and viewport guards passed\n";
}
