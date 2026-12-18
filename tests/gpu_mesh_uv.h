#pragma once
#include "vulkan/hooks.h"
#include <fstream>
#include <iomanip>

// The depth program accepts UVs, but the compiler emits no UV varying.
// The colour and depth passes use the same replacement mesh and texture.
struct MeshMaskFixture {
    VkPipeline colour{},depth{};

    static void write(unsigned hash,unsigned shadowHash) {
        const float uv[]{0,0,1,0,.5f,1};
        std::ofstream("gpu-case/Mods/cutout.vb",std::ios::binary).write(reinterpret_cast<const char *>(uv),sizeof(uv));
        std::ofstream("gpu-case/Mods/emission.efvk",std::ios::app)<<"\n[TextureOverrideMeshUV]\nhash="
            <<std::hex<<std::setfill('0')<<std::setw(8)<<hash<<R"(
match_first_index=30
match_index_count=3
run=CommandListMaskedPart
[TextureOverrideMeshUVShadow]
hash=)"<<std::setw(8)<<shadowHash<<R"(
match_first_index=9
match_index_count=3
run=CommandListMaskedPart
[CommandListMaskedPart]
if first_instance==7 || first_instance==8
    handling=skip
    vb1=ref ResourceMaskCoords
    ib=ref ResourceTriangle
    if first_instance==7
        material.cutout=ResourceCoverage
    else
        material.cutout=ResourceRed
    endif
    material=effects
    drawindexed=3,0,0
endif
[ResourceMaskCoords]
filename=cutout.vb
stride=8
)";
    }

    bool create(VkDevice d,VkGraphicsPipelineCreateInfo info,VkShaderModule ps,VkRenderPass z) {
        using namespace ef::vk;
        VkVertexInputBindingDescription bindings[]{
            {0,8,VK_VERTEX_INPUT_RATE_VERTEX},{1,8,VK_VERTEX_INPUT_RATE_VERTEX},{2,8,VK_VERTEX_INPUT_RATE_VERTEX}};
        VkVertexInputAttributeDescription attributes[]{
            {0,0,VK_FORMAT_R32G32_SFLOAT,0},{1,1,VK_FORMAT_R32G32_SFLOAT,0},{2,2,VK_FORMAT_R32G32_SFLOAT,0}};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount=input.vertexAttributeDescriptionCount=3;
        input.pVertexBindingDescriptions=bindings;input.pVertexAttributeDescriptions=attributes;
        info.pVertexInputState=&input;
        VkPipelineShaderStageCreateInfo stages[]{info.pStages[0],info.pStages[1]};
        stages[1].module=ps;
        info.pStages=stages;
        VkPipelineDepthStencilStateCreateInfo depthState{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        for (bool onlyDepth:{false,true}) {
            // The high detail colour pass pads the same float2 to 12
            // bytes. The shadow uses the unchanged 8-byte coordinates.
            bindings[1].stride=onlyDepth?8:12;
            const auto code=onlyDepth?
                "float4 main(float2 p:POSITION,float2 u:TEXCOORD0,float2 q:TEXCOORD1):SV_Position"
                "{return float4((p+q)*.5,abs(u.x)*.25,1);}":
                "void main(float2 p:POSITION,float2 u:TEXCOORD0,float2 q:TEXCOORD1,"
                "out float4 clip:SV_Position,out float2 uv:TEXCOORD0){clip=float4((p+q)*.5,0,1);uv=u;}";
            std::string error;
            auto program=ef::compile_hlsl(code,VK_SHADER_STAGE_VERTEX_BIT,error,false);
            if (program.empty()) return false;
            VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            ci.pCode=program.data();ci.codeSize=program.size()*4;
            if (onCreateShaderModule(d,&ci,nullptr,&stages[0].module)) return false;
            if (onlyDepth) {
                info.renderPass=z;info.stageCount=1;info.pColorBlendState=nullptr;
                depthState.depthTestEnable=depthState.depthWriteEnable=true;
                depthState.depthCompareOp=VK_COMPARE_OP_ALWAYS;
                info.pDepthStencilState=&depthState;
            }
            auto result=onCreateGraphicsPipelines(d,nullptr,1,&info,nullptr,onlyDepth?&depth:&colour);
            onDestroyShaderModule(d,stages[0].module,nullptr);
            if (result) return false;
        }
        return true;
    }

    void draw(VkCommandBuffer cmd,VkQueryPool pool,unsigned query,bool onlyDepth) const {
        using namespace ef::vk;
        onCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,onlyDepth?depth:colour);
        for (unsigned i=0;i<(onlyDepth?3u:1u);++i) {
            vkCmdBeginQuery(cmd,pool,query+i,0);
            // The last shadow has a different game LOD and the same Mod
            // mesh. The middle shadow still has a different mask.
            onCmdDrawIndexed(cmd,3,1,i==2?9:30,0,i==1?8:7);
            vkCmdEndQuery(cmd,pool,query+i);
        }
    }
    void release(VkDevice d) {
        ef::vk::onDestroyPipeline(d,colour,nullptr);
        ef::vk::onDestroyPipeline(d,depth,nullptr);
    }
};
