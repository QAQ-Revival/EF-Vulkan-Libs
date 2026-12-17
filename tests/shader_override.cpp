#include "script/scripts.h"
#include "shader/module_hash.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do { if (!(x)) { std::cerr<<"Failed line "<<__LINE__<<": "<<#x<<"\n";return 1;} } while (0)
int main() {
    const u32 words[]{0x07230203,0x00010300,1,2};
    CHECK(module_hash(words)==0x05712e0cf5df6c7cULL);
    const auto dir=std::filesystem::path("shader-override-case/Mods");
    std::filesystem::create_directories(dir);
    auto file=dir/"override.ini";
    std::ofstream(file)<<R"ini(namespace=Hooks
[Constants]
global $order=0
global $filter=0
global $unbound=0

[ShaderOverrideVertex]
hash=0x05712e0cf5df6c7c
filter_index=0.25
run=CommandListFirst
[CommandListFirst]
$order=$order*10+1
post $order=$order*10+5
[ShaderOverridePixel]
hash=01020304abcdef01
allow_duplicate_hash=true
$order=$order*10+2
post $order=$order*10+6
if ps == 1 && vs == 0.25
    $filter=1
endif
[ShaderOverrideExtra]
hash=01020304ABCDEF01
allow_duplicate_hash=true
if first_instance == 7
    handling=skip
endif
[TextureOverrideDraw]
hash=ffffffff
match_index_count=3
$order=$order*10+3
post $order=$order*10+4
[TextureOverrideBound]
hash=00000001
match_index_count=3
if vs === 0 && ps === null
    $unbound=1
endif

[ShaderOverrideEverything]
hash=ffffffffabcdef01
handling=skip
[ShaderOverrideFail]
hash=2222222222222222
$order=7
handling=skip
run=CommandListUnknown
[ShaderOverrideFilter]
hash=3333333333333333
filter_index=0
)ini";
    Scripts vm;
    vm.load(dir);
    constexpr uint64_t ps=0x01020304abcdef01ULL,vs=0x05712e0cf5df6c7cULL;
    CHECK(!vm.stats().invalid && vm.stats().shaderOverrides==6 && !vm.stats().shaderConflicts);
    CHECK(!vm.shader_overrides(0,0) && !vm.shader_overrides(0,0xabcdef01));
    auto hooks=vm.shader_overrides(vs,ps);
    CHECK(hooks && !hooks->skipOnly && hooks->commands.size()==3);
    Input draw{0xffffffff,3};
    draw.overrides=hooks.get();
    auto result=vm.execute(draw);
    CHECK(!result.failed && result.matched && !result.skip && result.draws.empty());
    CHECK(vm.value("$\\hooks\\order")==123456 && vm.value("$\\hooks\\filter")==1);
    draw.hash=draw.count=0;draw.vertices=3;draw.start=7;
    hooks=vm.shader_overrides(0,ps);
    draw.overrides=hooks.get();
    result=vm.execute(draw);
    CHECK(result.matched && result.skip && !result.failed && vm.value("$\\hooks\\order")==12345626);
    hooks=vm.shader_overrides(0,0xffffffffabcdef01ULL);
    draw.overrides=hooks.get();
    CHECK(hooks && hooks->skipOnly && vm.execute(draw).skip);
    hooks=vm.shader_overrides(0,0x2222222222222222ULL);
    draw.overrides=hooks.get();
    result=vm.execute(draw);
    CHECK(hooks && !hooks->skipOnly && result.failed && !result.skip && vm.value("$\\hooks\\order")==12345626);
    hooks=vm.shader_overrides(0,0x3333333333333333ULL);
    CHECK(hooks && hooks->pixel==0 && hooks->commands.empty() && !hooks->skipOnly);
    Input unbound{1,3};
    unbound.vertex.bound=true;
    CHECK(vm.execute(unbound).matched && vm.value("$\\hooks\\unbound")==1);

    std::ofstream(file)<<R"ini([ShaderOverrideShort]
hash=abcdef01
handling=skip
[ShaderOverrideUnknown]
hash=11111111abcdef01
match_unrecognised=1
handling=skip
[ShaderOverrideCondition]
hash=9999999999999999
condition=0
handling=skip
[ShaderOverrideDuplicate]
hash=4444444444444444
filter_index=17
[ShaderOverrideOther]
hash=4444444444444444
handling=skip
)ini";
    vm.load(dir);
    CHECK(vm.stats().invalid==3 && vm.stats().shaderConflicts==1);
    CHECK(!vm.shader_overrides(0,0x9999999999999999ULL));
    CHECK(!vm.shader_overrides(vs,ps) && !vm.shader_overrides(0,0x11111111abcdef01ULL));
    hooks=vm.shader_overrides(0,0x4444444444444444ULL);
    CHECK(hooks && hooks->pixel==17 && hooks->skipOnly);
    std::cout<<"Exact shader filters, command phases, rollback, duplicate detection and reload passed\n";
}
