#pragma once
#include "glow_fixture.h"
#include "vulkan/draw/variants.h"
#include "vulkan/runtime_state.h"
#include <fstream>
#include <iomanip>

namespace arguments_fixture {
inline int check_outputs(VkDevice d,PFN_vkGetDeviceProcAddr get,VkQueue queue,VkCommandBufferAllocateInfo allocate,
                         VkRenderPassBeginInfo pass,const VkImage *images,VkPipeline pipeline,auto bind) {
    using namespace ef::vk;
#define TARGET_FN(name) const auto name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name));CHECK(name)
    TARGET_FN(AllocateCommandBuffers);TARGET_FN(BeginCommandBuffer);TARGET_FN(FreeCommandBuffers);
    TARGET_FN(CmdBeginRenderPass);TARGET_FN(CmdEndRenderPass);TARGET_FN(CmdDraw);
#undef TARGET_FN
    const auto dir=std::filesystem::path("gpu-case/target-bindings");
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"test.ini")<<"[ShaderOverrideMask]\nhash="<<std::hex<<std::setw(16)<<std::setfill('0')
        <<rt->pipelines.at(pipeline).ps.moduleHash<<R"ini(
if first_instance==0
    ResourceColor=ref o0
    handling=skip
    run=CustomShaderColor
endif
[CustomShaderColor]
run=BuiltInCommandListUnbindAllRenderTargets
o0=ref ResourceColor
o1=null
draw=from_caller
)ini";
    rt->scripts.load(dir);
    CHECK(!rt->scripts.stats().invalid);
    reload_graphics(false);
    for (bool restore:{false,true}) {
        VkCommandBuffer cmd{};
        VK(AllocateCommandBuffers(d,&allocate,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(BeginCommandBuffer(cmd,&begin));
        CmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        bind(cmd);
        VkClearAttachment black[2]{};
        black[0].aspectMask=black[1].aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        black[1].colorAttachment=1;
        VkClearRect rect{pass.renderArea,0,1};
        vkCmdClearAttachments(cmd,2,black,1,&rect);
        CmdDraw(cmd,3,1,0,0);
        if (restore) CmdDraw(cmd,3,1,0,1);
        CmdEndRenderPass(cmd);
        GlowFixture pixels[2];
        for (u32 i=0;i<2;++i) CHECK(pixels[i].record(d,rt->memory,cmd,images[i]));
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(queue,1,&submit,{}));
        VK(vkQueueWaitIdle(queue));
        FreeCommandBuffers(d,allocate.commandPool,1,&cmd);
        std::cout<<"Rebound colour and normal alpha";
        for (u32 i=0;i<2;++i) {
            void *mapped{};
            VK(vkMapMemory(d,pixels[i].memory,0,32,0,&mapped));
            auto rgba=static_cast<const unsigned char *>(mapped);
            std::cout<<' '<<int(rgba[3]);
            for (u32 j=0;j<8;++j) {
                CHECK(rgba[j*4+3]==(i?(restore?255:0):64));
                if (i && !restore) CHECK(!rgba[j*4] && !rgba[j*4+1] && !rgba[j*4+2]);
            }
            vkUnmapMemory(d,pixels[i].memory);
            vkDestroyBuffer(d,pixels[i].buffer,nullptr);
            vkFreeMemory(d,pixels[i].memory,nullptr);
        }
        std::cout<<'\n';
    }
    return 0;
}
}
