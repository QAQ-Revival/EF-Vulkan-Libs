#pragma once
#include <filesystem>
#include <fstream>

namespace overlay_fixture {
inline void multipass(const std::filesystem::path &dir) {
    std::ofstream(dir/"multipass.ini")<<R"([ResourceHigh]
type=Texture2D
format=R16G16B16A16_FLOAT
width=13
height=17
[ResourceLow]
type=Texture2D
format=R8G8B8A8_UNORM
width=32
height=16
[ResourceAlias]
[Present]
clear=ResourceHigh
clear=ResourceLow 0.0
ResourceAlias=ref ResourceHigh
run=CustomShaderSeed
ps-t1=ResourceAlias
x87=0.125
run=CustomShaderLow
ps-t1=ResourceLow
x87=1
run=CustomShaderHigh
ps-t1=ResourceAlias
x87=1/9
run=CustomShaderLow
ps-t1=ResourceLow
x87=1
run=CustomShaderWindow
; Feedback invalidates High. Its consumer would paint the window red.
ps-t1=ResourceAlias
run=CustomShaderHigh
x87=-1
run=CustomShaderWindow
; A clear starts a fresh lifetime and permits sampling again.
clear=ResourceHigh 0.75 0.25
run=CustomShaderCheck
ps-t1=null
[CustomShaderSeed]
vs=seed.hlsl
ps=seed.hlsl
o0=set_viewport ResourceHigh
y87=rt_width
z87=rt_height
blend=disable
topology=triangle_list
draw=3,0
[CustomShaderLow]
vs=transfer.hlsl
ps=transfer.hlsl
o0=set_viewport ResourceLow
blend=add one one
topology=triangle_list
draw=3,0
[CustomShaderHigh]
vs=transfer.hlsl
ps=transfer.hlsl
o0=set_viewport ResourceHigh
blend=add one one
topology=triangle_list
draw=3,0
[CustomShaderWindow]
vs=transfer.hlsl
ps=transfer.hlsl
o0=set_viewport bb
blend=disable
topology=triangle_list
draw=3,0
[CustomShaderCheck]
vs=transfer.hlsl
ps=transfer.hlsl
o0=set_viewport bb
x87=-2
blend=add one one
topology=triangle_list
draw=3,0
)";
    std::ofstream(dir/"triangle.hlsli")<<R"(
Texture1D<float4> IniParams : register(t120);
#ifdef VERTEX_SHADER
float4 main(uint vertex:SV_VertexID):SV_Position {
    return float4(float2((vertex<<1)&2,vertex&2)*2-1,0,1);
}
#endif
)";
    std::ofstream(dir/"seed.hlsl")<<R"(
#include "triangle.hlsli"
#ifdef PIXEL_SHADER
float4 main():SV_Target {
    return float4(0,IniParams[87].y==13 && IniParams[87].z==17 ? 2 : 0,0,1);
}
#endif
)";
    std::ofstream(dir/"transfer.hlsl")<<R"(
#include "triangle.hlsli"
#ifdef PIXEL_SHADER
Texture2D<float4> Input : register(t1);
float4 main():SV_Target {
    float k=IniParams[87].x;
    float v=Input.Load(int3(10,12,0)).g;
    if (k==-1) return float4(1,v,0,1);
    if (k==-2) return v==0.25 ? float4(0,0.125,0,1) : float4(1,0,0,1);
    return float4(0,v*k,0,1);
}
#endif
)";
}
}
