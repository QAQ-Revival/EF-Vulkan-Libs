#pragma once
#include <filesystem>
#include <fstream>

namespace overlay_fixture {
inline void write(const std::filesystem::path &dir) {
    std::ofstream(dir/"layers.ini")<<R"([Present]
run=CustomShaderLayers
[CustomShaderLayers]
vs=layers.hlsl
ps=layers.hlsl
vs-t2=ResourceBlue
ps-t2=ResourceIcon
ps-t7=ResourceRed
x87=0.75
drawinstanced=4,0,7,3
drawinstanced=4,2,7,3
vs-t2=null
ps-t2=null
ps-t7=null
[ResourceIcon]
filename=icon.dds
[ResourceBlue]
filename=blue.dds
[ResourceRed]
filename=red.dds
)";
    std::ofstream(dir/"ports.hlsli")<<R"(
Texture1D<float4> IniParams : register(t120);
Texture2D<float4> Common : register(t2);
struct V { float4 position:SV_Position; float2 uv:TEXCOORD0; };
)";
    std::ofstream(dir/"layers.hlsl")<<R"(
#include "ports.hlsli"
#ifdef VERTEX_SHADER
V main(uint vertex:SV_VertexID,uint actor:SV_InstanceID) {
    V v;
    uint i=vertex-7;
    v.uv=float2(i&1,i>>1);
    float scale=Common.Load(int3(0,0,0)).b;
    v.position=float4((v.uv*2-1)*(actor==4?scale:0),0,1);
    return v;
}
#endif
#ifdef PIXEL_SHADER
Texture2D<float4> Detail : register(t7);
float4 main(V i):SV_Target0 {
    float green=Common.Load(int3(i.uv,1)).g;
    float red=Detail.Load(int3(i.uv,0)).r;
    return float4(0,green*red,0,1)*IniParams[87].x;
}
#endif
)";
}

inline void textures(const std::filesystem::path &dir,uint32_t (&dds)[37]) {
    for (uint32_t i=32;i<37;++i) dds[i]=0xffff0000;
    std::ofstream(dir/"blue.dds",std::ios::binary).write(reinterpret_cast<char*>(dds),sizeof(dds));
    for (uint32_t i=32;i<37;++i) dds[i]=0xff0000ff;
    std::ofstream(dir/"red.dds",std::ios::binary).write(reinterpret_cast<char*>(dds),sizeof(dds));
}
}
