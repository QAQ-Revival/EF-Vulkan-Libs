#pragma once
#include "vulkan/draw/variants.h"
#include "vulkan/runtime_state.h"
#include <fstream>
#include <iomanip>

namespace private_fixture {
inline void sources(const std::filesystem::path &dir,bool enabled,uint64_t hash=0) {
    std::filesystem::create_directories(dir);
    std::ofstream f(dir/"layers.ini");
    if (!enabled) return;
    if (hash) {
        f<<"[ShaderOverrideProcess]\nhash="<<std::hex<<std::setw(16)<<std::setfill('0')<<hash<<"\n";
    } else {
        // Discover the same queue requirements at device creation without
        // making this test entry participate in the main geometry fixture.
        f<<"[TextureOverrideInactive]\nhash=aa00bbb2\nmatch_index_count=7000001\n";
    }
    f<<R"ini(if first_instance >= 6
    handling=skip
    if first_instance == 6
        clear=ResourceLow 0
    else
        clear=ResourceLow 1
    endif
    ps-t0=ref ResourceLow
    draw=from_caller
elif first_instance != 3
    handling=skip
    if first_instance == 4
        ResourceHigh=ref ResourceArray
    elif first_instance == 5
        ResourceHigh=ref ResourceMS
    endif
    clear=ResourceHigh
    clear=ResourceLow
    x87=first_instance
    run=CustomShaderSeed
    if first_instance != 2
        ps-t1=ref ResourceHigh
    else
        ps-t1=null
    endif
    run=CustomShaderCopy
    ps-t1=null
    ps-t0=ref ResourceLow
    draw=from_caller
endif
[ResourceHigh]
type=Texture2D
array=1
mips=1
msaa=1
width=8
height=8
format=R16G16B16A16_FLOAT
[ResourceLow]
type=Texture2D
width=4
height=4
format=R8G8B8A8_UNORM
[ResourceArray]
type=Texture2D
array=2
width=8
height=8
format=R16G16B16A16_FLOAT
[ResourceMS]
type=Texture2D
msaa=4
width=8
height=8
format=R16G16B16A16_FLOAT
[CustomShaderSeed]
vs=seed.hlsl
ps=seed.hlsl
run=BuiltInCommandListUnbindAllRenderTargets
o0=set_viewport ResourceHigh
topology=triangle_list
blend=disable
draw=3,0
[CustomShaderCopy]
vs=seed.hlsl
ps=copy.hlsl
run=BuiltInCommandListUnbindAllRenderTargets
o0=set_viewport ResourceLow
topology=triangle_list
blend=disable
draw=3,0
)ini";
    std::ofstream(dir/"seed.hlsl")<<R"(
Texture1D<float4> IniParams : register(t120);
#ifdef VERTEX_SHADER
float4 main(uint i:SV_VertexID):SV_Position {
    return float4(float2((i<<1)&2,i&2)*2-1,0,1);
}
#endif
#ifdef PIXEL_SHADER
float4 main():SV_Target {return float4(2*IniParams[87].x,0,0,1);}
#endif
)";
    std::ofstream(dir/"copy.hlsl")<<R"(
Texture2D<float4> Source : register(t1);
float4 main():SV_Target {return Source.Load(int3(3,4,0))*0.4;}
)";
}

inline int run(VkDevice d,PFN_vkGetDeviceProcAddr get,VkQueue queue,VkCommandBufferAllocateInfo allocate,
               VkRenderPassBeginInfo pass,VkPipeline pipeline,auto bind) {
    using namespace ef::vk;
#define PRIVATE_FN(name) const auto name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name));CHECK(name)
    PRIVATE_FN(AllocateCommandBuffers);PRIVATE_FN(BeginCommandBuffer);PRIVATE_FN(FreeCommandBuffers);
    PRIVATE_FN(CmdBeginRenderPass);PRIVATE_FN(CmdEndRenderPass);PRIVATE_FN(CmdDraw);
#undef PRIVATE_FN
    const auto dir=std::filesystem::path("gpu-case/private");
    const auto hash=rt->pipelines.at(pipeline).ps.moduleHash;
    CHECK(hash && rt->privateQueue && rt->privateQueue!=queue);
    sources(dir,true,hash);
    rt->scripts.load(dir);reload_graphics(false);
    CHECK(!rt->scripts.stats().invalid && rt->scripts.stats().privatePasses==2);
    const auto &metrics=rt->metrics;
    const auto submitted=metrics.privateDraws,hits=metrics.privateHits,misses=metrics.privateMisses;
    constexpr ef::u32 count=11;
    VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    ci.queryType=VK_QUERY_TYPE_OCCLUSION;ci.queryCount=count;
    VkQueryPool queries{};
    VK(vkCreateQueryPool(d,&ci,nullptr,&queries));
    VkCommandBuffer cmd{};
    VK(AllocateCommandBuffers(d,&allocate,&cmd));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(BeginCommandBuffer(cmd,&begin));
    vkCmdResetQueryPool(cmd,queries,0,count);
    CmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
    bind(cmd);
    // Seed a dark mask, reuse it, render a bright mask, then try an
    // incomplete chain. A final untouched game draw tests state restore.
    const ef::u32 first[]{0,0,1,1,2,4,5,6,7,7,3};
    for (ef::u32 i=0;i<count;++i) {
        vkCmdBeginQuery(cmd,queries,i,0);
        CmdDraw(cmd,3,1,0,first[i]);
        vkCmdEndQuery(cmd,queries,i);
    }
    CmdEndRenderPass(cmd);
    VK(vkEndCommandBuffer(cmd));
    const bool held=rt->privateBytes && *rt->privateBytes;
    sources(dir,false);
    rt->scripts.load(dir);reload_graphics(false);
    CHECK(!rt->offscreen);
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.commandBufferCount=1;info.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(queue,1,&info,{}));VK(vkQueueWaitIdle(queue));
    ef::u32 result[count]{};
    VK(vkGetQueryPoolResults(d,queries,0,count,sizeof(result),result,4,VK_QUERY_RESULT_WAIT_BIT));
    FreeCommandBuffers(d,allocate.commandPool,1,&cmd);
    vkDestroyQueryPool(d,queries,nullptr);
    std::cout<<"Private pass samples";
    for (auto v:result) std::cout<<" "<<v;
    std::cout<<" submissions="<<metrics.privateDraws-submitted<<" hits="<<metrics.privateHits-hits
             <<" rejected="<<metrics.privateMisses-misses<<std::endl;
    CHECK(held && !*rt->privateBytes);
    CHECK(!result[0] && !result[1] && !result[7] && result[10]);
    for (ef::u32 i=2;i<count;++i) if (i!=7) CHECK(result[i]==result[10]);
    CHECK(metrics.privateDraws-submitted==4 && metrics.privateHits-hits==3 && metrics.privateMisses-misses==3);
    return 0;
}
}
