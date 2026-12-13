#pragma once
#include <filesystem>
#include <fstream>
#include <iomanip>

namespace fade_fixture {
inline constexpr auto rule=R"ini(
[ShaderRegexSoftFade]
shader_model=ps_5_0
temps=ctrl
[ShaderRegexSoftFade.Pattern]
(?<header>ps_5_0.*\n(?:dcl_.*\n)*?dcl_temps\h+\d+.*\n)(?<body>.*?round_ni\h+r\d+\.xy.*\n.*?mul\h+.*l\(52\.982918\).*\n)(?<discard>discard_nz\h+r\d+\.\w+.*\n)(?<tail>(?:.*\n)*?ret)
[ShaderRegexSoftFade.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
[ShaderRegexSoftFade.Pattern.Replace]
${header}
${body}
ld_indexable(texture1d)(float,float,float,float) ${ctrl}.xyzw, l(171, 0), t120.xyzw\n
if_z ${ctrl}.y\n
${discard}
endif\n
${tail}
)ini";

inline void write(const std::filesystem::path &dir,unsigned hash) {
    std::ofstream(dir/"fade.ini")<<"namespace=fade\n"<<rule<<
        "[TextureOverrideFade]\nhash="<<std::hex<<std::setfill('0')<<std::setw(8)<<hash<<R"ini(
match_index_count=3
match_first_index=30
match_first_instance=>=36
if first_instance >= 36 && first_instance <= 38
    handling=skip
    y171=first_instance==37
    draw=from_caller
    y171=0
endif
)ini";
}
} // namespace fade_fixture
