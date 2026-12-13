#include "script/scripts.h"
#include <fstream>
#include <iostream>

#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(5)<<"\n";return 1;}} while (0)

int main() {
    using namespace ef;
    namespace fs=std::filesystem;
    const fs::path mods="phase-case/Mods";
    fs::create_directories(mods);
    // Callers precede their callees, and the callback is assigned at execution.
    std::ofstream(mods/"a.ini")<<R"(namespace=Phase
[Constants]
global $trace=0
global $copy=0
global $stored=0

[TextureOverrideRegular]
hash=12345678
match_index_count=3
handling=skip
$trace=0
run=CommandListOuter
drawindexed=3,$trace,0

[CommandListOuter]
if first_index == 0
    run=CommandListInner
elif first_index == 1
    CommandListAlias=ref CommandListInner
    run=CommandListAlias
else
    $trace=7
endif
$trace=$trace*10+3

[TextureOverrideExplicit]
hash=12345679
match_index_count=3
handling=skip
$trace=0
pre run=CommandListOuter
drawindexed=3,$trace,0
post run=CommandListInner
post $copy=$trace

[TextureOverrideShader]
hash=1234567a
match_index_count=3
handling=skip
$trace=0
run=CustomShaderNested
drawindexed=3,$trace,0
[CustomShaderNested]
run=CommandListInner
$trace=$trace*10+3

[TextureOverrideCheck]
hash=1234567b
match_index_count=3
handling=skip
$trace=0
checktextureoverride=ps-t2
drawindexed=3,$trace,0

[TextureOverrideCheckPre]
hash=1234567c
match_index_count=3
handling=skip
$trace=0
pre checktextureoverride=ps-t2
drawindexed=3,$trace,0
[Present]
run=CommandListFrame
)";
    std::ofstream(mods/"z.ini")<<R"(namespace=Phase
[CommandListInner]
local $before=2
$trace=$trace*10+1
post $trace=$trace*10+$before
[CommandListFrame]
$stored=$stored*10+5
post $stored=$stored*10+6
[TextureOverrideTextureA]
hash=87654321
match_priority=1
$trace=$trace*10+1
post $trace=$trace*10+3
[TextureOverrideTextureB]
hash=87654321
match_priority=2
$trace=$trace*10+2
post $trace=$trace*10+4
)";
    Scripts vm;
    vm.load(mods);
    CHECK(!vm.stats().invalid);
    auto draw=[&](u32 hash,u32 first,u32 during,u32 after) {
        Input in{hash,3,first};
        in.imageHashes[2]=0x87654321;
        auto o=vm.execute(in);
        auto trace=vm.value("$\\phase\\trace");
        if (o.failed || o.draws.size()!=1 || o.draws[0].draw.first!=during || trace!=after) {
            std::cerr<<"draws="<<o.draws.size()<<" before="<<(o.draws.empty()?0:o.draws[0].draw.first)
                     <<" after="<<trace<<" reason="<<o.reason<<"\n";
            return false;
        }
        return true;
    };
    CHECK(draw(0x12345678,0,13,132));
    CHECK(draw(0x12345678,1,13,132));
    CHECK(draw(0x12345678,2,73,73));
    CHECK(draw(0x12345679,0,132,13212));
    CHECK(vm.value("$\\phase\\copy")==13212);
    CHECK(draw(0x1234567a,0,132,132));
    CHECK(draw(0x1234567b,0,12,1234));
    CHECK(draw(0x1234567c,0,1234,1234));
    vm.present();
    CHECK(vm.value("$\\phase\\stored")==56 && !vm.stats().errors);
}
