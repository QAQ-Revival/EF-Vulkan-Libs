#pragma once
#include <fstream>
#include <iomanip>

// A caller replay uses its own pixel shader and a file mask. A separate
// explicit draw uses a replacement vertex shader. Both must restore the
// game's pipeline and descriptors for the very next unmodified draw.
inline void custom_graphics_fixture(uint32_t hash) {
    std::ofstream("gpu-case/Mods/graphics.ini")<<std::hex<<std::setfill('0')
        <<"[TextureOverrideGraphics]\nhash="<<std::setw(8)<<hash<<R"(
match_first_index=30
match_index_count=3
if first_instance == 10 && $signature && vs == 44
    handling=skip
    run=CustomShaderMask
elif first_instance == 12
    handling=skip
    run=CustomShaderScale
elif first_instance == 13
    handling=skip
    run=CustomShaderMismatch
endif
[ShaderRegexSignature]
shader_model=ps_5_0
$signature=1
post $signature=0
[ShaderRegexSignature.Pattern]
dcl_output o1\.xyzw\n
[ShaderRegexVertex]
shader_model=vs_5_0
filter_index=44
[ResourceCoverage]
filename=coverage.dds
[CustomShaderMask]
ps=coverage.hlsl
cull=none
blend=ADD ONE ZERO
alpha=ADD ONE ZERO
ps-t100=ref ResourceCoverage
x180=0.999
draw=from_caller
[CustomShaderScale]
vs=scale.hlsl
x237=0.25
drawindexed=3,30,0
[CustomShaderMismatch]
ps=wrong.hlsl
draw=from_caller
)";
    std::ofstream("gpu-case/Mods/result.hlsli")<<R"(
struct Result {float4 color:SV_Target0;float4 normal:SV_Target1;};
)";
    std::ofstream("gpu-case/Mods/coverage.hlsl")<<R"(
#include "result.hlsli"
Texture1D<float4> IniParams : register(t120);
Texture2D<float4> Mask : register(t100);
Result main(float4 p:SV_Position,float2 uv:TEXCOORD0) {
    if (Mask.Load(int3(uv.x<0.5 ? 0:1,0,0)).a<IniParams[180].x) discard;
    Result r;r.color=1;r.normal=0;return r;
}
)";
    std::ofstream("gpu-case/Mods/scale.hlsl")<<R"(
Texture1D<float4> IniParams : register(t120);
struct Output {float4 position:SV_Position;float2 uv:TEXCOORD0;};
Output main(float2 a:POSITION0,float2 b:POSITION1) {
    Output r;
    r.position=float4((a+b)*IniParams.Load(int2(237,0)).x,0,1);
    r.uv=a*0.5+0.5;
    return r;
}
)";
    std::ofstream("gpu-case/Mods/wrong.hlsl")<<R"(
#include "result.hlsli"
Result main(float4 p:SV_Position,float4 missing:TEXCOORD0) {
    if (missing.w<2) discard;
    Result r;r.color=missing;r.normal=0;return r;
}
)";
}
