#pragma once
namespace ef {
inline constexpr char menuShader[]=R"(
Texture1D<float4> IniParams : register(t120);
Texture2D<float4> Widget : register(t100);
SamplerState LinearSampler : register(s0);
struct Vertex {float4 position : SV_Position;float2 uv : TEXCOORD0;};
#ifdef VERTEX_SHADER
Vertex main(uint vertex:SV_VertexID) {
    Vertex v;
    float2 corner=float2(vertex&1,vertex>>1);
    float4 region=IniParams[2];
    v.uv=all(region.zw>0)?region.xy+corner*region.zw:corner;
    float4 rect=IniParams[0];
    float2 p=rect.xy+corner*rect.zw;
    v.position=float4(2*p.x-1,1-2*p.y,0,1);
    return v;
}
#else
float4 main(Vertex v):SV_Target0 {
    float4 options=IniParams[1];
    float4 color=options.x>0 ? Widget.SampleLevel(LinearSampler,v.uv,0) : float4(0.10,0.11,0.14,0.94);
    if (options.y>0) color.rgb=lerp(color.rgb,float3(1,1,1),0.13);
    if (options.z<=0) color.a*=0.5;
    if (options.w>=0) {
        float progress=saturate(options.w);
        float marker=max(fwidth(v.uv.x)*2.0,0.004);
        if (abs(v.uv.x-progress)<marker) color=float4(1,1,1,1);
        else if (v.uv.x<progress && v.uv.y>=0.72) color=float4(1,0.29,0.49,1);
    }
    return color;
}
#endif
)";
}
