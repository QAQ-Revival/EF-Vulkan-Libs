#include "script/scripts.h"
#include <fstream>
#include <iostream>

namespace fs=std::filesystem;
#define CHECK(x) do { if (!(x)) { std::cerr<<"Line "<<__LINE__<<": " #x "\n";return 1; } } while (0)

int main() {
    const fs::path mods="scope-case/Mods";
    fs::create_directories(mods);
    std::ofstream(mods/"legacy.ini")<<R"(namespace=Compatibility
[Constants]
global $before=0
global $after=0
[ShaderRegexLegacy]
shader_model=ps_5_0
filter_index=14.5
vk_material_textures=main diffuse=t70 when=y172
$before=$before+1
post $after=$after+1
[TextureOverrideOther]
hash=11112222
match_index_count=6
drawindexed=6,0,0
)";
    std::ofstream(mods/"costume.ini")<<"[TextureOverrideOld]\nhash=99999999\nhandling=skip\n";
    std::ofstream(mods/"costume.efvk")<<R"([TextureOverrideCloth]
hash=11112222
match_index_count=3
handling=skip
material.diffuse=ResourceA
ResourceSaved=ref material.diffuse
material=textures
material.intensity=8
material.intensity=material.intensity*(0.25+0.75*0.5)
material.glow=ResourceA
material=effects
material.diffuse=ResourceB
material.intensity=7
material=save
run=CommandListInner
material=restore
drawindexed=3,3,0
material.glow=material.diffuse
material=textures
material=effects
drawindexed=3,6,0
material.diffuse=ResourceSaved
material=save-active
material=clear
material.normal=ResourceA
material=restore-active
drawindexed=3,9,0
material=textures
drawindexed=3,12,0
[CommandListInner]
material=save-active
material=clear-effects
material.diffuse=ResourceC
material.discard=null
material=textures
drawindexed=3,0,0
material=restore-active
material=clear
[TextureOverrideAbort]
hash=11112223
match_index_count=3
handling=skip
material=save
material.intensity=900
drawindexed=3,0,0
if first_instance
material=restore-active
endif
[TextureOverrideDefaults]
hash=11112224
match_index_count=3
if material.intensity == 1 && material.mix == 1 && material.diffuse === null
drawindexed=3,0,0
endif
[ResourceSaved]
[ResourceA]
filename=a.dds
[ResourceB]
filename=b.dds
[ResourceC]
filename=c.dds
)";
    const auto manifest=mods/"ef-vulkan.mod";
    std::ofstream(manifest)<<"version=1\nrequires=base-textures,glow\nentry=costume.ini\n";
    ef::Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1 && vm.interested(0x99999999,3,0));
    std::ofstream(manifest)<<"version=1\nrequires=base-textures,glow,material-state\nentry=costume.ini\n";
    vm.load(mods);
    CHECK(!vm.stats().fallbackPacks && vm.stats().features.state);
    ef::Input input{0x11112222,3};
    input.pixelFilter=vm.material_filter(false);
    input.outputs=3;input.pixelViews=8;input.materials={1,2,3};
    auto result=vm.execute(input);
    CHECK(input.pixelFilter==14.5f && result.nativeOnly);
    CHECK(vm.value("$\\compatibility\\before")==0 && vm.value("$\\compatibility\\after")==0);
    input.count=6;
    auto other=vm.execute(input);
    CHECK(!other.nativeOnly && !other.failed && other.draws.size()==1 && !other.draws[0].glow);
    CHECK(vm.value("$\\compatibility\\before")==1 && vm.value("$\\compatibility\\after")==1);
    input.count=3;
    auto &draws=result.draws;
    CHECK(!result.failed && draws.size()==5);
    auto name=[&](int n,int slot) {
        const auto &v=draws[n].slots.get(ef::DrawSlots::PixelViews,slot);
        return v.data?v.data->file.filename():fs::path{};
    };
    CHECK(name(0,1)=="c.dds" && !draws[0].glow);
    CHECK(name(1,1)=="a.dds" && draws[1].glow && draws[1].glow->shift[3]==5);
    CHECK(name(2,1)=="b.dds" && draws[2].glow && draws[2].glow->shift[3]==7);
    CHECK(draws[2].glow->texture.data->file.filename()=="b.dds");
    CHECK(name(3,1)=="b.dds" && draws[3].glow==draws[2].glow);
    CHECK(name(4,1).empty() && name(4,3)=="a.dds");
    for (int start:{0,1}) {
        input.hash=0x11112223;input.start=start;
        auto failed=vm.execute(input);
        CHECK(failed.failed && !failed.skip && failed.draws.empty());
        input.hash=0x11112224;
        auto next=vm.execute(input);
        CHECK(!next.failed && next.draws.size()==1 && !next.draws[0].glow);
    }
    std::ofstream(mods/"costume.efvk")<<R"([TextureOverridePartial]
hash=11112222
match_index_count=3
handling=skip
material.diffuse=ResourceA
material.normal=ResourceNormal
material=textures
material.hue=180
material.mix=0.5
material=effects
material.diffuse=ResourceC
if material.main
    ResourceOld=ref material.active.diffuse
    material.active.diffuse=ResourceB
    material.active.glow=ResourceA
    material.active.intensity=3
    drawindexed=3,0,0
    material.active.diffuse=ResourceOld
    material.active.hue_turns=material.active.hue_turns+0.5
    drawindexed=3,3,0
    material.active.effects_enabled=0
    material.active.textures_enabled=0
    drawindexed=3,6,0
    material.active.effects_enabled=1
    material=textures
    drawindexed=3,9,0
elif material.shadow
    drawindexed=3,12,0
endif
[ResourceA]
filename=a.dds
[ResourceB]
filename=b.dds
[ResourceC]
filename=c.dds
[ResourceNormal]
filename=normal.dds
[ResourceOld]
)";
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1 && vm.interested(0x99999999,3,0));
    std::ofstream(manifest)<<"version=1\nrequires=base-textures,glow,active-material\nentry=costume.ini\n";
    vm.load(mods);
    CHECK(vm.stats().features.active && !vm.stats().fallbackPacks);
    input.hash=0x11112222;
    result=vm.execute(input);
    CHECK(!result.failed && draws.size()==4);
    CHECK(name(0,1)=="b.dds" && name(1,1)=="a.dds" && name(1,3)=="normal.dds");
    CHECK(draws[0].glow && draws[0].glow->shift[0]==.25f && draws[0].glow->shift[3]==3);
    CHECK(draws[1].glow && draws[1].glow->shift[0]==.75f);
    CHECK(!draws[2].glow && name(2,1).empty() && name(2,3).empty());
    CHECK(draws[3].glow && name(3,1)=="c.dds" && name(3,3).empty());
    input.outputs=31;
    result=vm.execute(input);
    CHECK(draws.size()==1 && draws[0].draw.first==12 && !draws[0].glow);
    input.materials={-1,-1,-1};
    CHECK(vm.execute(input).draws.empty());
    std::ofstream(mods/"costume.efvk")<<R"([TextureOverrideMask]
hash=11112222
match_index_count=3
material.discard=ref ResourceDiscard
material=textures
ResourceSaved=ref material.active.discard
material.active.discard=null
material.active.discard=ref ResourceSaved
[ResourceDiscard]
filename=discard.dds
[ResourceSaved]
)";
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    std::ofstream(manifest)<<"version=1\nrequires=base-textures,active-material,discard\nentry=costume.ini\n";
    vm.load(mods);
    CHECK(vm.stats().features.discard && !vm.stats().fallbackPacks);
    CHECK(vm.execute(input).draws.empty());
    input.discardSlot=7;
    result=vm.execute(input);
    CHECK(draws.size()==1 && name(0,7)=="discard.dds" && !draws[0].cutout.data);
}
