#include "script/scripts.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>

#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(5)<<"\n";return 1;}} while (0)

int main() {
    namespace fs=std::filesystem;
    const fs::path mods="key-case/Mods";
    fs::create_directories(mods);
    std::ofstream(mods/"keys.ini")<<R"(namespace=Test
[Constants]
global $a=0
global $b=20
global $shared=7
global $n=0
global $phase=0
global $last=0
global $blank=8
global $carry=0
global $limited=2
global $slow=0
global $toggle=3
global $enabled=1
global $loads=0
global $releases=0
global $costume=6
[KeyCycle]
key=right
back=left
type=cycle
$a=0,0,1
$b=10,20,30
run=CommandListStep
[CommandListStep]
$phase=$b
post $last=$b
[KeyManual]
key=f
back=r
type=cycle
smart=false
wrap=false
$limited=0,1,2
$carry=11,22
$blank=1,,3
[KeyTop]
type=hold
key=h
$shared=9
[KeyOther]
key=k
type=hold
$shared=10
[KeyToggle]
type=toggle
key=t
$toggle=8
run=CommandListCount
[CommandListCount]
$n=$n+1
post $n=$n+10
[KeySlow]
key=s
type=hold
delay=100
release_delay=100
transition=400
transition_type=cosine
release_transition=200
$slow=10
[KeyParams]
type=cycle
key=z
x225=0,1
condition=true
run=CommandListA,CommandListB
[CommandListA]
$n=100
[CommandListB]
$n=200
[PresetCostume]
condition=$enabled
unique_triggers_required=2
$costume=9
run=CommandListCostume
[CommandListCostume]
$loads=$loads+1
post $releases=$releases+1
[TextureOverrideOne]
hash=00123456
match_index_count=3
preset=Costume
[TextureOverrideTwo]
hash=00123457
match_index_count=3
preset=PresetCostume
[TextureOverrideBlock]
hash=00123458
match_index_count=3
exclude_preset=Costume
[TextureOverrideFail]
hash=00123459
match_index_count=3
preset=Costume
run=CommandListMissing
)";
    ef::Scripts vm;
    vm.load(mods);
    auto value=[&](std::string key){return vm.value("$\\test\\"+key);};
    auto frame=[&](float time,std::set<std::string> keys,bool focused=true) {
        ef::Frame f;
        f.time=time;
        f.focused=focused;
        f.pressed=[&](std::string_view key){return keys.contains(std::string(key));};
        vm.present(f);
    };
    float tick=0;
    auto tap=[&](std::string name) {frame(tick+=0.01f,{name});frame(tick+=0.01f,{});};
    // The first two presets share $a. Synchronization must also compare $b.
    tap("right");
    CHECK(value("a")==1 && value("b")==30 && value("phase")==20 && value("last")==30);
    tap("left");
    CHECK(value("a")==0 && value("b")==20);
    tap("left");tap("left");
    CHECK(value("b")==30);
    tap("f");
    CHECK(value("limited")==0 && value("blank")==1 && value("carry")==11);
    tap("f");
    CHECK(value("limited")==1 && value("blank")==1 && value("carry")==22);
    tap("f");tap("f");
    CHECK(value("limited")==2 && value("blank")==3 && value("carry")==22);
    tap("r");
    CHECK(value("limited")==1 && value("blank")==3);
    tap("t");
    CHECK(value("toggle")==8 && value("n")==1);
    tap("t");
    CHECK(value("toggle")==3 && value("n")==11);
    tap("z");CHECK(value("n")==200);
    tap("z");CHECK(value("n")==100);
    frame(1,{"h"});CHECK(value("shared")==9);
    frame(2,{"h","k"});CHECK(value("shared")==10);
    frame(3,{"k"});CHECK(value("shared")==10);
    frame(4,{"k"},false);CHECK(value("shared")==7);
    frame(5,{"s"});frame(5.05f,{});
    CHECK(value("slow")==0);
    frame(6,{"s"});frame(6.10f,{"s"});frame(6.20f,{"s"});
    CHECK(std::abs(value("slow")-1.464466f)<0.001f);
    frame(6.51f,{"s"});CHECK(value("slow")==10);
    frame(7,{});frame(7.05f,{});CHECK(value("slow")==10);
    frame(7.11f,{});frame(7.21f,{});
    CHECK(std::abs(value("slow")-5)<0.001f);
    frame(7.32f,{});CHECK(value("slow")==0 && !vm.stats().errors);
    const auto activations=vm.stats().keyActivations;
    auto hit=[&](unsigned n){return !vm.execute({0x00123455+n,3}).failed;};
    CHECK(hit(1) && hit(1));
    frame(8,{});
    CHECK(value("costume")==6 && !value("loads"));
    for (int i=0;i<2;++i) {
        CHECK(hit(1) && hit(2));
        frame(9.f+i,{});
        CHECK(value("costume")==9 && value("loads")==1 && !value("releases"));
    }
    CHECK(hit(2) && hit(3) && hit(1));
    frame(11,{});
    CHECK(value("costume")==6 && value("releases")==1);
    CHECK(hit(2) && hit(1));
    frame(12,{});
    CHECK(value("costume")==9 && value("loads")==2);
    frame(13,{});
    CHECK(value("costume")==6 && value("releases")==2 && !vm.stats().errors);
    CHECK(hit(1) && !hit(4));
    frame(14,{});
    CHECK(value("costume")==6 && value("loads")==2 && vm.stats().errors==1);
    CHECK(vm.stats().keyActivations==activations);
}
