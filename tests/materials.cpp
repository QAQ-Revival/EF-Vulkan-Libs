#include "script/scripts.h"
#include <fstream>
#include <iostream>

namespace fs=std::filesystem;
#define CHECK(x) do { if (!(x)) { std::cerr<<"Line "<<__LINE__<<": " #x "\n";return 1; } } while (0)

int main() {
    const fs::path root="materials-case", mods=root/"Mods", dir=mods/"Outfit";
    fs::create_directories(dir/"misc");
    std::ofstream(root/"d3dx.ini")<<R"([Include]
include=Mods\Outfit\body.ini
include=Mods\Outfit\body.vkini
)";
    std::ofstream(dir/"body.ini")<<"[TextureOverrideDX]\nhash=00000011\nhandling=skip\n";
    std::ofstream(dir/"body.vkini")<<"[TextureOverrideLegacy]\nhash=00000022\nhandling=skip\n";
    std::ofstream(dir/"misc/face.ini")<<"[TextureOverrideFace]\nhash=00000033\nhandling=skip\n";
    std::ofstream(dir/"body.efvk")<<R"([TextureOverrideBody]
hash=aa112233
match_index_count=3
handling=skip
material.diffuse=ref ResourceMain
material.normal=ResourceNormal
material=textures
drawindexed=3,0,0
material.lightmap=ResourceLight
material=textures
drawindexed=3,3,0
material=clear
drawindexed=3,6,0
[ResourceMain]
filename=body.dds
[ResourceNormal]
filename=normal.dds
[ResourceLight]
filename=lighting.dds
)";
    constexpr auto face=R"([TextureOverrideFace]
hash=bb112233
match_index_count=3
material.diffuse=ref Resource\Mods\Outfit\body.ini\Main
material=textures
)";
    std::ofstream(dir/"misc/face.efvk")<<face;
    std::ofstream(mods/"other.ini")<<"[TextureOverrideOther]\nhash=cc112233\nmatch_index_count=3\ndrawindexed=3,0,0\n";
    const auto manifest=dir/"ef-vulkan.mod";
    constexpr auto valid="version=1\nrequires=base-textures\nentry=body.ini\nentry=misc/face.ini\n";
    std::ofstream(manifest)<<valid;
    ef::Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==2 && vm.stats().files==3 && vm.stats().fallbackPacks==0);
    CHECK(vm.shader_rules().empty() && !vm.interested(0x22,3,0) && !vm.interested(0x33,3,0));
    auto audit=ef::load(mods);
    CHECK(!audit.by_hash.contains(0x22) && audit.pending.contains(0xaa112233));
    ef::Input in{0xaa112233,3};
    in.materials={4,6,1};in.pixelViews=96;
    auto first=vm.execute(in);
    CHECK(!first.failed && first.draws.size()==3);
    auto texture=[](const ef::Packet &packet,ef::u32 slot) {
        auto &v=packet.slots.get(ef::DrawSlots::PixelViews,slot);
        return v.data?v.data->file.filename():fs::path{};
    };
    CHECK(texture(first.draws[0],4)=="body.dds" && texture(first.draws[0],1)=="normal.dds");
    CHECK(texture(first.draws[1],4).empty() && texture(first.draws[1],6)=="lighting.dds");
    CHECK(first.draws[2].slots.bindings.empty() && !first.draws[0].params);
    in.hash=0xbb112233;
    auto implicit=vm.execute(in);
    CHECK(implicit.skip && implicit.draws.size()==1 && texture(implicit.draws[0],4)=="body.dds");
    in.hash=0xcc112233;
    auto legacy=vm.execute(in);
    CHECK(legacy.draws.size()==1 && legacy.draws[0].slots.bindings.empty());
    // Reload with partial or unsupported packages. Neither entry may switch alone.
    auto fallback=[&] {
        vm.load(mods);
        return vm.stats().nativeEntries==0 && vm.stats().fallbackPacks==1 && vm.stats().files==3 &&
            vm.interested(0x22,3,0) && vm.interested(0x33,3,0) && !vm.interested(0x11,3,0) &&
            !vm.interested(0xaa112233,3,0) && ef::load(mods).by_hash.contains(0x22);
    };
    std::ofstream(manifest)<<valid<<"entry=missing.ini\n";
    CHECK(fallback());
    std::ofstream(manifest)<<"version=2\nrequires=base-textures\nentry=body.ini\n";
    CHECK(fallback());
    std::ofstream(manifest)<<"version=1\nrequires=unknown\nentry=body.ini\n";
    CHECK(fallback());
    std::ofstream(manifest)<<valid<<"entry=../outside.ini\n";
    CHECK(fallback());
    std::ofstream(manifest)<<valid;
    std::ofstream(dir/"misc/face.efvk")<<face<<"material.unknown=ResourceMain\n";
    CHECK(fallback());
    std::ofstream(dir/"misc/face.efvk")<<face;
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==2 && !vm.stats().fallbackPacks);
    // The declaration may be the only source in a native-only package.
    std::ofstream(dir/"solo.efvk")<<"[TextureOverrideSolo]\nhash=12345678\nhandling=skip\n";
    std::ofstream(manifest)<<valid<<"entry=solo.ini\n";
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==3 && vm.interested(0x12345678,3,0));
    std::ofstream(dir/"misc/ef-vulkan.mod")<<"version=1\nrequires=base-textures\nentry=face.ini\n";
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().fallbackPacks==1 && vm.interested(0x22,3,0));
    fs::remove(dir/"misc/ef-vulkan.mod");
    // A script using a newer effect must declare it. Replaying two
    // materials must preserve the first set of parameters through cleanup.
    std::ofstream(dir/"misc/face.efvk")<<R"([TextureOverrideLight]
hash=bb112233
match_index_count=3
handling=skip
material.glow=ResourceColor
material.hue=first_instance*120
material.mix=0.5
material.saturation=-20
material.value=40
material.intensity=2
material=effects
drawindexed=3,0,0
material.glow=ResourceColor
material=effects
drawindexed=3,3,0
material=effects
drawindexed=3,6,0
[ResourceColor]
filename=glow.dds
)";
    std::ofstream(manifest)<<valid;
    CHECK(fallback());
    std::ofstream(manifest)<<"version=1\nrequires=base-textures, glow\nentry=body.ini\nentry=misc/face.ini\n";
    vm.load(mods);
    CHECK(vm.stats().features.glow && vm.shader_rules().empty());
    in.hash=0xbb112233;in.outputs=3;in.start=3;
    auto lit=vm.execute(in);
    CHECK(!lit.failed && lit.draws.size()==3 && lit.draws[0].glow && lit.draws[1].glow && !lit.draws[2].glow);
    CHECK((lit.draws[0].glow->shift==std::array<float,4>{.5f,-.1f,.2f,2}));
    CHECK((lit.draws[1].glow->shift==std::array<float,4>{0,0,0,1}));
    CHECK(!lit.draws[0].params && lit.draws[0].slots.bindings.empty());
    in.outputs=31;
    auto shadow=vm.execute(in);
    CHECK(shadow.draws.size()==3 && !shadow.draws[0].glow && !shadow.draws[1].glow);
    std::ofstream(dir/"misc/face.efvk")<<R"([TextureOverrideCoverage]
hash=bb112233
match_index_count=3
handling=skip
material.cutout=ResourceMask
material=clear-effects
material=effects
material.diffuse=ResourceColor
material=clear-textures
material=textures
drawindexed=3,0,0
material=clear-effects
drawindexed=3,3,0
material=clear-textures
drawindexed=3,6,0
[ResourceMask]
filename=mask.dds
[ResourceColor]
filename=color.dds
)";
    CHECK(fallback());
    std::ofstream(manifest)<<"version=1\nrequires=base-textures, cutout\nentry=body.ini\nentry=misc/face.ini\n";
    vm.load(mods);
    CHECK(vm.stats().features.cutout && !vm.stats().features.glow);
    for (unsigned outputs:{0,1,3,31}) {
        in.outputs=outputs;
        auto coverage=vm.execute(in);
        CHECK(coverage.draws.size()==3 && coverage.draws[0].cutout.data);
        CHECK(!coverage.draws[1].cutout.data && texture(coverage.draws[1],4)=="color.dds");
        CHECK(!coverage.draws[2].cutout.data && texture(coverage.draws[2],4).empty());
    }
    std::ofstream(dir/"misc/face.efvk")<<R"([TextureOverrideRain]
hash=bb112233
match_index_count=3
material.rain=ResourceWater
material=textures
[ResourceWater]
filename=water.dds
)";
    CHECK(fallback());
    std::ofstream(manifest)<<"version=1\nrequires=base-textures, rain\nentry=body.ini\nentry=misc/face.ini\n";
    vm.load(mods);
    in.outputs=3;
    CHECK(vm.stats().features.rain && vm.execute(in).draws.empty());
    in.rainSlot=7;
    auto wet=vm.execute(in);
    CHECK(wet.draws.size()==1 && texture(wet.draws[0],7)=="water.dds" && !wet.draws[0].rainSample.data);
    in.singleRainSample=true;
    auto drops=vm.execute(in);
    CHECK(drops.draws.size()==1 && texture(drops.draws[0],7).empty() && drops.draws[0].rainSample.data);
    CHECK(drops.draws[0].rainSample.data->file.filename()=="water.dds");
}
