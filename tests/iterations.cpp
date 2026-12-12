#include "script/scripts.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed "<<__LINE__<<": " #x "\n"; return 1;}}while(0)
int main() {
    const auto mods=std::filesystem::path("iteration-case/Mods");
    std::filesystem::create_directories(mods);
    auto write=[&](std::string sideEffect={},std::string groups="2",std::string bind="ref ResourceA") {
        std::ofstream f(mods/"repeat.ini");
        f<<R"([Present]
run=CustomShaderAB
run=CustomShaderBA
run=CustomShaderAB
run=CustomShaderBA
run=CustomShaderAB
run=CustomShaderBA
run=CustomShaderEnd
[ResourceA]
type=RWStructuredBuffer
stride=4
array=2
[ResourceB]
type=RWStructuredBuffer
stride=4
array=2
[CustomShaderAB]
cs=step.hlsl
cs-t2=ref ResourceA
cs-u1=ref ResourceB
dispatch=2,1,1
cs-t2=null
cs-u1=null
[CustomShaderBA]
cs=step.hlsl
cs-t2=ref ResourceB
cs-u1=)"<<bind<<"\n"<<sideEffect<<"\ndispatch="<<groups<<R"(,1,1
cs-u1=null
cs-t2=null
[CustomShaderEnd]
cs=end.hlsl
dispatch=1,1,1
)";
    };
    Scripts vm;
    unsigned calls=0,hints=0,ends=0;
    bool accept=false;
    vm.set_dispatch([&](const auto &file,Compute &cs) {
        if (file.filename()=="end.hlsl") {
            ++ends;
            return !cs.iterations.count && !cs.inputs[2] && !cs.uav[1];
        }
        ++calls;
        if (cs.iterations.count) {
            ++hints;
            if (cs.iterations.input!=2 || cs.iterations.output!=1 || cs.iterations.count!=6) return false;
            cs.iterations.completed=accept;
        }
        return cs.inputs[2].data && cs.uav[1].data;
    });
    auto simulate=[&] {
        calls=hints=ends=0;
        vm.load(mods);
        vm.present();
        return !vm.stats().invalid && !vm.stats().errors && vm.stats().dispatches==7 && ends==1;
    };
    write();
    CHECK(simulate() && calls==6 && hints==1);
    const auto instructions=vm.stats().instructions;
    accept=true;
    CHECK(simulate() && calls==1 && hints==1 && vm.stats().instructions==instructions);
    write("$count=$count+1");
    CHECK(simulate() && calls==6 && !hints);
    write("","1");
    CHECK(simulate() && calls==6 && !hints);
    write("","2","copy ResourceA");
    CHECK(simulate() && calls==6 && !hints);
}
