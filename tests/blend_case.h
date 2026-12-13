#pragma once
#include <filesystem>
#include <fstream>
inline auto fixture() {
    const std::filesystem::path mods="blend-case/Mods";
    std::filesystem::create_directories(mods);
    std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,cutout,glow\nentry=cloth.ini\n";
    std::ofstream(mods/"cloth.ini")<<"; local compatibility fixture\n";
    std::ofstream(mods/"cloth.efvk")<<R"(
[TextureOverrideTest]
hash=11223344
match_index_count=3
material.cutout=ResourceMask
material.glow=ResourceMask
material.intensity=1
material=effects
$opacity=0.25
run=CustomShaderMaterial
$opacity=0.75
run=CustomShaderMaterial
drawindexed=3,0,0

[CustomShaderMaterial]
blend=ADD BLEND_FACTOR INV_BLEND_FACTOR
blend_factor[0]=$opacity
blend_factor[1]=$opacity
blend_factor[2]=$opacity
blend_factor[3]=$opacity
handling=skip
drawindexed=3,0,0

[ResourceMask]
filename=mask.dds

[TextureOverrideInvalid]
hash=55223344
match_index_count=3
run=CustomShaderBad

[CustomShaderBad]
blend=add blend_factor inv_blend_factor
blend_factor[0]=0
blend_factor[1]=1
blend_factor[2]=0.5
blend_factor[3]=nan
drawindexed=3,0,0
)";
    return mods;
}
