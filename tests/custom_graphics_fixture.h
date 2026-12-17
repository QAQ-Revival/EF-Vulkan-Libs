#pragma once
#include <fstream>
#include <iomanip>

inline void vertex_draw_fixture(uint32_t hash) {
    std::ofstream("gpu-case/Mods/vertex-draw.ini")<<std::hex<<std::setfill('0')
        <<"[TextureOverrideVB]\nhash="<<std::setw(8)<<hash<<R"(
match_vertex_count=3
match_first_vertex=0
match_instance_count=1
match_first_instance=>=31
handling=skip
if first_instance==31 && draw_type==3 && vertex_count==3 && index_count==0
    draw=from_caller
elif first_instance==32 && draw_type==3 && source_draw_type==5
    vb0=ResourceAutoTriangle
    draw=auto
    draw=from_caller
    draw=auto
elif first_instance==32 && draw_type==3 && source_draw_type==3
    draw=3,0
    drawinstanced=3,1,0,0
elif first_instance==34
    draw=3,0
    draw=3,999
endif
[ResourceAutoTriangle]
filename=m.vb
stride=8
)";
}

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
elif first_instance == 16
    handling=skip
    vs-cb0=ref vs-cb1->Region(256,16)
    draw=from_caller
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
void main(float2 a:POSITION0,float2 b:POSITION1,out float4 position:SV_Position0,out float2 uv:TEXCOORD0) {
    position.xy=(a+b)*IniParams.Load(int2(237,0)).x;
    position.zw=float2(0,1);
    uv=a*0.5+0.5;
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

// Restrict the scissor to the upper half. The D3D triangle points up, so
// the top contains 1/4 of the samples. A vertical mirror gives 3/4 while
// the total area (and a full-frame occlusion query) is unchanged.
struct ViewportFixture {
    VkPipeline fixed{},dynamic{};
    static constexpr uint32_t queries=4;
    bool create(VkDevice d,PFN_vkCreateGraphicsPipelines createPipeline,VkGraphicsPipelineCreateInfo info) {
        auto vp=*info.pViewportState;
        const VkRect2D top{{0,0},{32,16}};
        vp.pScissors=&top;
        info.pViewportState=&vp;
        if (createPipeline(d,nullptr,1,&info,nullptr,&fixed)!=VK_SUCCESS) return false;
        const VkDynamicState kind=VK_DYNAMIC_STATE_VIEWPORT;
        VkPipelineDynamicStateCreateInfo states{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        states.dynamicStateCount=1;
        states.pDynamicStates=&kind;
        info.pDynamicState=&states;
        vp.pViewports=nullptr;
        return createPipeline(d,nullptr,1,&info,nullptr,&dynamic)==VK_SUCCESS;
    }
    void record(VkCommandBuffer cmd,VkQueryPool pool,uint32_t first,PFN_vkCmdBindPipeline bind,
                PFN_vkCmdSetViewport viewport,PFN_vkCmdDrawIndexed draw) const {
        for (uint32_t i=0;i<queries;++i) {
            if (i<2) bind(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,i?dynamic:fixed);
            if (i) {
                const VkViewport v{0,i==2?32.f:0.f,32,i==2?-32.f:32.f,0,1};
                viewport(cmd,0,1,&v);
            }
            vkCmdBeginQuery(cmd,pool,first+i,0);
            draw(cmd,3,1,30,0,12);
            vkCmdEndQuery(cmd,pool,first+i);
        }
    }
};
