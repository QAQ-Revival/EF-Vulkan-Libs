#pragma once
#include "vulkan/draw/variants.h"
#include "vulkan/runtime_state.h"
#include <iomanip>
#include <fstream>

namespace arguments_fixture {
// Exercise the registered pipeline after its shader modules have been
// destroyed. The input still belongs to the previous GPU query pass.
inline int check_overrides(VkDevice d,PFN_vkGetDeviceProcAddr get,VkQueue queue,VkCommandBufferAllocateInfo allocate,
                           VkRenderPassBeginInfo pass,VkBuffer data,VkPipeline pipeline,auto bind) {
    using namespace ef::vk;
#define OVERRIDE_FN(name) const auto name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name));CHECK(name)
    OVERRIDE_FN(AllocateCommandBuffers);OVERRIDE_FN(BeginCommandBuffer);OVERRIDE_FN(FreeCommandBuffers);
    OVERRIDE_FN(CmdBeginRenderPass);OVERRIDE_FN(CmdEndRenderPass);
    OVERRIDE_FN(CmdDrawIndexedIndirectCount);OVERRIDE_FN(CmdDrawIndexed);OVERRIDE_FN(CmdDraw);
#undef OVERRIDE_FN
    const auto dir=std::filesystem::path("gpu-case/overrides");
    std::filesystem::create_directories(dir);
    const auto hash=rt->pipelines.at(pipeline).ps.moduleHash;
    CHECK(hash);
    VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    ci.queryType=VK_QUERY_TYPE_OCCLUSION;
    ci.queryCount=3;
    VkQueryPool queries{};
    VK(vkCreateQueryPool(d,&ci,nullptr,&queries));
    const auto skipped=rt->metrics.indirectMiss.shaderSkips;
    u32 base[3]{};
    for (u32 mode=0;mode<10;++mode) {
        std::ofstream settings(dir/"test.ini");
        if (mode>=6) {
            if (mode==9) settings<<"[ShaderOverrideAlongside]\nhash="<<std::hex<<std::setw(16)
                                <<std::setfill('0')<<hash<<"\nhandling=skip\n";
            settings<<"[ShaderRegexTarget]\nshader_model=ps_5_0\nfilter_index=23\n";
            if (mode!=8) settings<<"if ps == "<<(mode==9?1:23)<<"\npre checktextureoverride=ps-t0\nendif\n";
            settings<<"[ShaderRegexTarget.Pattern]\ndcl_output o"<<(mode==7?7:1)<<"\\.xyzw\\n\n";
            settings<<"[TextureOverrideByFormat]\nmatch_format=R8G8B8A8_UNORM\n"
                      "match_type=Texture2D\nmatch_width=1\nmatch_height=1\nhandling=skip\n";
        } else if (mode!=3) {
            settings<<"[ShaderOverrideTest]\nhash="<<std::hex<<std::setw(16)<<std::setfill('0')<<(hash^(mode==0))<<"\n";
            if (mode==2) settings<<"if vertex_count == 3 || index_count == 3\n";
            settings<<"handling=skip\n";
            if (mode==2) settings<<"endif\n";
            if (mode>=4) {
                settings<<"ResourceA=ref o0\nResourceB=ref o1\nrun=CustomShaderRebind\n"
                          "[CustomShaderRebind]\nrun=BuiltInCommandListUnbindAllRenderTargets\n"
                          "o1=ref ResourceB\no0=set_viewport ref "<<(mode==4?"ResourceA":"ResourceB")
                        <<"\ndraw=from_caller\ndraw=from_caller\n";
            }
        }
        settings.close();
        rt->scripts.load(dir);
        CHECK(!rt->scripts.stats().invalid);
        reload_graphics(false);
        CHECK(rt->pipelines.at(pipeline).shader_commands()==(mode==1 || mode==2 ||
              mode==4 || mode==5 || mode==6 || mode==9));
        CHECK(rt->pipelines.at(pipeline).regexCommands==(mode==6 || mode==9));
        VkCommandBuffer cmd{};
        VK(AllocateCommandBuffers(d,&allocate,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(BeginCommandBuffer(cmd,&begin));
        vkCmdResetQueryPool(cmd,queries,0,3);
        CmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        bind(cmd);
        for (u32 i=0;i<3;++i) {
            vkCmdBeginQuery(cmd,queries,i,0);
            if (!i) CmdDrawIndexed(cmd,3,1,3,0,0);
            else if (i==1) CmdDraw(cmd,3,1,0,0);
            else CmdDrawIndexedIndirectCount(cmd,data,0,data,64,2,24);
            vkCmdEndQuery(cmd,queries,i);
        }
        CmdEndRenderPass(cmd);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount=1;info.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(queue,1,&info,{}));
        VK(vkQueueWaitIdle(queue));
        u32 result[3]{};
        VK(vkGetQueryPoolResults(d,queries,0,3,sizeof(result),result,4,VK_QUERY_RESULT_WAIT_BIT));
        FreeCommandBuffers(d,allocate.commandPool,1,&cmd);
        std::cout<<"ShaderOverride mode="<<mode<<" samples="<<result[0]<<','<<result[1]<<','<<result[2]<<'\n';
        for (u32 i=0;i<3;++i) {
            if (mode==0) {base[i]=result[i];CHECK(base[i]);}
            const bool skip=mode==1 || ((mode==2 || mode==6 || mode==9) && i!=2);
            const auto repetitions=mode==4 && i!=2?2u:1u;
            CHECK(result[i]==(skip?0:base[i]*repetitions));
        }
    }
    CHECK(rt->metrics.indirectMiss.shaderSkips==skipped+1);
    vkDestroyQueryPool(d,queries,nullptr);
    return 0;
}
}
