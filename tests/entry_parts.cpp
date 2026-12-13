#include "script/scripts.h"
#include <fstream>
#include <iostream>

namespace fs=std::filesystem;
using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;}}while(0)
int main() {
    const auto mods=fs::path("entry-parts-case/Mods"),dir=mods/"pack",parts=dir/"pieces";
    fs::create_directories(parts);
    fs::create_directories(dir/"DISABLED-old");
    fs::create_directories(dir/"child");
    std::ofstream(dir/"child/ef-vulkan.mod")<<"version=1\nrequires=base-textures\nentry=other.ini\n";
    std::ofstream(dir/"child/other.efvk")<<"[Constants]\nglobal $ok=1\n";
    std::ofstream(dir/"screen.ini")<<"[TextureOverrideDX]\nhash=00000011\nhandling=skip\n";
    std::ofstream(dir/"screen.vkini")<<"[TextureOverrideBridge]\nhash=00000022\nhandling=skip\n";
    std::ofstream(dir/"mesh.ini")<<"[TextureOverrideOld]\nhash=00000033\nhandling=skip\n";
    std::ofstream(dir/"mesh.efvk")<<"[TextureOverrideNative]\nhash=00000044\nhandling=skip\n";
    std::ofstream(dir/"screen.efvk")<<"namespace=Parts\n[NativeMenuPage]\nactive=1\ndesign=500,500\ntoggle=f7";
    // Deliberately reverse filename order and split a section across files.
    std::ofstream(parts/"z.efpart")<<"button=1,0,0,100,100,ResourceIcon,NativeActionNext";
    std::ofstream(parts/"a.efpart")<<R"([NativeActionNext]
cycle=$choice,3
[ResourceIcon]
filename=icon.dds
[TextureOverrideParts]
hash=12345678
match_index_count=3
handling=skip
drawindexed=3,$choice,0
)";
    std::ofstream(parts/"namespace.efpart")<<"namespace=other\n";
    std::ofstream(parts/"empty.efpart")<<"; comment only\n";
    std::ofstream(dir/"DISABLED-old/extra.efpart")<<"[Constants]\nglobal $old=1\n";
    std::ofstream(dir/"child/extra.efpart")<<"[Constants]\nglobal $other=1\n";
    std::ofstream(mods/"extra.efpart")<<"[Constants]\nglobal $outside=1\n";
    std::ofstream(mods/"include.ini")<<"[Include]\ninclude=pack/pieces/a.efpart\n";
    Scripts vm;
    auto loadCase=[&](std::string extra,bool enabled=true) {
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,menu"<<(enabled?",entry-parts":"")
            <<"\nentry=screen.ini\npart=pieces/z.efpart\npart=pieces/a.efpart\n"<<extra<<"entry=mesh.ini\n";
        vm.load(mods);
    };
    loadCase("");
    CHECK(vm.stats().nativeEntries==3 && !vm.stats().invalid && !vm.stats().fallbackPacks);
    CHECK(!vm.interested(0x22,3,0) && vm.interested(0x44,3,0));
    CHECK(ef::load(mods).pending_match(0x12345678,3,0));
    auto press=[&](const char *key) {
        Frame f;f.width=f.height=500;f.cursorX=f.cursorY=.1f;
        f.pressed=[key](std::string_view v){return v==key;};
        vm.present(f);
    };
    press("f7");press("");press("lbutton");
    CHECK(vm.overlay().size()==1);
    CHECK(vm.overlay()[0].image.data->file==fs::absolute(dir/"icon.dds"));
    auto result=vm.execute(Input{0x12345678,3});
    CHECK(result.skip && result.draws.size()==1 && result.draws[0].draw.first==1);
    auto previous=[&] {
        return vm.stats().fallbackPacks==1 && vm.stats().nativeEntries==1 && vm.interested(0x22,3,0) &&
            vm.interested(0x33,3,0) && !vm.interested(0x44,3,0) && !vm.interested(0x12345678,3,0);
    };
    loadCase("",false);CHECK(previous());
    for (auto part:{"missing.efpart","pieces/empty.efpart","pieces/a.efpart","pieces/NAMESPACE.efpart",
                    "child/extra.efpart","../extra.efpart","DISABLED-old/extra.efpart","mesh.efvk"}) {
        loadCase("part="+std::string(part)+"\n");
        CHECK(previous());
    }
    std::ofstream(parts/"a.efpart",std::ios::app)<<"bad_instruction=1\n";
    loadCase("");CHECK(previous());
}
