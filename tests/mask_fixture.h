#pragma once
#include <filesystem>
#include <fstream>
#include <iomanip>

namespace mask_fixture {
inline constexpr auto rule=R"ini(
[ShaderRegexThreshold]
shader_model=ps_5_0
temps=g dimension coord mask
[ShaderRegexThreshold.Pattern]
(?ms)\A(?=.*^dcl_input_ps linear v1\.xy(?:zw)?\n)(?<header>.*?^dcl_temps \d+\n)
[ShaderRegexThreshold.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
dcl_resource_texture2d (float,float,float,float) t83
[ShaderRegexThreshold.Pattern.Replace]
${header}
ld_indexable(texture1d)(float,float,float,float) ${g}.xyzw, l(191, 0), t120.xyzw\n
eq ${g}.z, ${g}.z, l(19.5)\n
if_nz ${g}.z\n
resinfo_indexable(texture2d)(float,float,float,float) ${dimension}.xy, l(0), t83.xyzw\n
add ${dimension}.z, ${dimension}.x, ${dimension}.y\n
if_nz ${dimension}.z\n
frc ${coord}.xy, v1.xyxx\n
mul ${coord}.xy, ${coord}.xyxx, ${dimension}.xyxx\n
ftou ${coord}.xy, ${coord}.xyxx\n
mov ${coord}.zw, l(0, 0, 0, 0)\n
ld_indexable(texture2d)(float,float,float,float) ${mask}.w, ${coord}.xyzz, t83.xyzw\n
lt ${mask}.x, ${mask}.w, l(0.999)\n
discard_nz ${mask}.x\n
endif\n
endif\n
)ini";

inline void write(const std::filesystem::path &dir,unsigned hash) {
    std::ofstream(dir/"coverage.ini")<<"namespace=mask\n"<<rule<<
        "[TextureOverrideThreshold]\nhash="<<std::hex<<std::setfill('0')<<std::setw(8)<<hash<<R"ini(
match_index_count=3
match_first_index=30
match_first_instance=>=41
handling=skip
x172=0
z191=19.5
if first_instance != 43
    ps-t83=ref ResourceMask
endif
if first_instance == 42
    z191=20
endif
draw=from_caller
z191=0
[ResourceMask]
filename=coverage.dds
)ini";
}
} // namespace mask_fixture
