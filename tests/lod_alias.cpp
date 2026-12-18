#include "script/scripts.h"
#include <filesystem>
#include <fstream>
#include <iostream>

#define CHECK(x) do { if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;} } while(0)

int main() {
    namespace fs=std::filesystem;
    const fs::path root="lod-case",mods=root/"Mods",pack=mods/"Hero"/"Hero_Modular";
    fs::remove_all(root);
    fs::create_directories(pack);
    auto manifest=[&](const char *features) {
        std::ofstream(pack/"ef-vulkan.mod")<<"version=1\nrequires=base-textures"<<features<<"\nentry=model.ini\n";
    };
    // The LOD0 section also serves the game's LOD2 draw of the same part.
    // draw_lod tells the commands which LOD the game drew.
    auto script=[&](bool explicitLod2) {
        std::ofstream file(pack/"model.efvk");
        file<<R"([TextureOverrideBody]
hash=11111111
match_first_index=0
match_index_count=3
lod_alias=2,22222222,6,9
handling=skip
if draw_lod == 2
    drawindexed=3,6,0
else
    drawindexed=3,0,0
endif
)";
        if (explicitLod2) file<<R"([TextureOverrideBodyLOD2]
hash=22222222
match_first_index=6
match_index_count=9
handling=skip
drawindexed=3,9,0
)";
    };
    ef::Scripts vm;
    auto run=[&](unsigned hash,unsigned count,unsigned first)->long {
        ef::Input in{hash,count,first};
        in.outputs=3;
        auto out=vm.execute(in);
        if (out.failed) return -2;
        return out.draws.empty()?-1:long(out.draws[0].draw.first);
    };
    manifest("");
    script(false);
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1); // lod_alias requires the capability.
    manifest(",lod0-lock");
    vm.load(mods);
    CHECK(!vm.stats().fallbackPacks && !vm.stats().invalid && vm.stats().lodAliases==1);
    CHECK(run(0x11111111,3,0)==0 && run(0x22222222,9,6)==6);
    CHECK(run(0x22222222,9,0)==-1 && run(0x22222222,8,6)==-1); // Only the declared draw.
    // The pack's own LOD2 section wins over the alias. No double draw.
    script(true);
    vm.load(mods);
    CHECK(run(0x22222222,9,6)==9);
    script(false);
    // Master switch and per-pack switch.
    std::ofstream(root/"ef-vulkan-options.ini")<<"[native]\nlod0=off\n";
    vm.load(mods);
    CHECK(!vm.options().lod0 && run(0x22222222,9,6)==-1 && run(0x11111111,3,0)==0);
    fs::remove(root/"ef-vulkan-options.ini");
    std::ofstream(root/"ef-vulkan-lod0.ini")<<"[lod0]\n; comment\nHero\\Hero_Modular = off\nOther/Pack=on\n";
    vm.load(mods);
    CHECK(vm.options().lod0Valid && run(0x22222222,9,6)==-1);
    std::ofstream(root/"ef-vulkan-lod0.ini")<<"[lod0]\nhero/hero_modular=on\n";
    vm.load(mods);
    CHECK(run(0x22222222,9,6)==6);
    std::ofstream(root/"ef-vulkan-lod0.ini")<<"[lod0]\nhero/hero_modular=maybe\n";
    vm.load(mods);
    CHECK(!vm.options().lod0Valid && run(0x22222222,9,6)==6);
    fs::remove(root/"ef-vulkan-lod0.ini");
    // A first index of * matches any first index, like a section without match_first_index.
    std::ofstream(pack/"model.efvk")<<R"([TextureOverrideBody]
hash=11111111
match_index_count=3
lod_alias=1, 33333333, *, 12
handling=skip
if draw_lod == 1
    drawindexed=3,1,0
else
    drawindexed=3,0,0
endif
)";
    vm.load(mods);
    CHECK(!vm.stats().invalid && vm.stats().lodAliases==1);
    CHECK(run(0x33333333,12,0)==1 && run(0x33333333,12,40)==1 && run(0x33333333,11,0)==-1);
    std::cout<<"LOD alias: routed with draw_lod, own sections win, master and per-pack switches, any first index\n";
    return 0;
}
