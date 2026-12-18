#pragma once
#include "shader_override_fixture.h"
#include "target_binding_fixture.h"
#include "private_pass_fixture.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace arguments_fixture {
// Reuse completed occlusion queries from the geometry test. Both batch
// counts and one command field are written by the GPU, after recording.
inline int run(VkDevice d,PFN_vkGetDeviceProcAddr get,VkQueue queue,VkCommandBufferAllocateInfo allocate,
               VkRenderPassBeginInfo pass,VkQueryPool queries,VkPipeline pipeline,const VkImage *targets,auto bind) {
    using namespace ef::vk;
#define PROBE_FN(name) const auto name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name));CHECK(name)
    PROBE_FN(CreateBuffer);PROBE_FN(BindBufferMemory);PROBE_FN(DestroyBuffer);
    PROBE_FN(AllocateCommandBuffers);PROBE_FN(BeginCommandBuffer);PROBE_FN(FreeCommandBuffers);
    PROBE_FN(CmdBeginRenderPass);PROBE_FN(CmdEndRenderPass);
    PROBE_FN(CmdDrawIndexedIndirectCount);PROBE_FN(CmdDrawIndirect);
#undef PROBE_FN
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size=128;
    ci.usage=VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|
             VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer data{};
    VK(CreateBuffer(d,&ci,nullptr,&data));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(d,data,&req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=req.size;
    const auto &m=rt->memory;
    while (ai.memoryTypeIndex<m.memoryTypeCount &&
           (!(req.memoryTypeBits&(1u<<ai.memoryTypeIndex)) ||
            !(m.memoryTypes[ai.memoryTypeIndex].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) ++ai.memoryTypeIndex;
    CHECK(ai.memoryTypeIndex<m.memoryTypeCount);
    VkDeviceMemory memory{};
    VK(vkAllocateMemory(d,&ai,nullptr,&memory));
    VK(BindBufferMemory(d,data,memory,0));
    const auto root=std::filesystem::path("gpu-case/hunting");
    std::ofstream(root/"ef-vulkan-hunting.ini")<<"[hunting]\nenabled=1\narguments=1\n";
    auto &hunt=rt->hunting;
    hunt.configure(root,rt->log);
    hunt.advance(rt->frame-1,rt->log,true,true,false);
    const auto log=[] {
        rt->log.flush();
        std::ifstream file("gpu-case/ef-vulkan.log");
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    for (bool submit:{false,true}) {
        VkCommandBuffer cmd{};
        VK(AllocateCommandBuffers(d,&allocate,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(BeginCommandBuffer(cmd,&begin));
        VkDrawIndexedIndirectCommand a{3,1,0,0,0},b{3,1,3,0,0};
        vkCmdUpdateBuffer(cmd,data,0,sizeof(a),&a);
        vkCmdUpdateBuffer(cmd,data,24,sizeof(b),&b);
        const u32 direct[]{1,0,0};
        vkCmdUpdateBuffer(cmd,data,52,sizeof(direct),direct);
        vkCmdCopyQueryPoolResults(cmd,queries,1,1,data,48,4,VK_QUERY_RESULT_WAIT_BIT);
        vkCmdCopyQueryPoolResults(cmd,queries,0,2,data,64,4,VK_QUERY_RESULT_WAIT_BIT);
        VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        ready.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;ready.dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                             0,1,&ready,0,nullptr,0,nullptr);
        CmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        bind(cmd);
        CmdDrawIndexedIndirectCount(cmd,data,0,data,64,2,24);
        CmdDrawIndexedIndirectCount(cmd,data,0,data,68,2,24);
        CmdDrawIndirect(cmd,data,48,1,16);
        CmdEndRenderPass(cmd);
        VK(vkEndCommandBuffer(cmd));
        CHECK(rt->recordings.at(cmd).arguments);
        if (submit) {
            VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            info.commandBufferCount=1;info.pCommandBuffers=&cmd;
            VK(vkQueueSubmit(queue,1,&info,{}));
            VK(vkQueueWaitIdle(queue));
        }
        CHECK(log().find("hunt arguments ")==std::string::npos);
        FreeCommandBuffers(d,allocate.commandPool,1,&cmd);
        if (!submit) CHECK(log().find("hunt arguments ")==std::string::npos);
    }
    hunt.advance(rt->frame,rt->log,true,false,false);
    const auto rows=log();
    CHECK(rows.find("draws=2 sampled=2 indirect=1 args=b")!=rows.npos);
    CHECK(rows.find("/24/20 count=3 instances=1 first=3 base=0 start=0")!=rows.npos);
    CHECK(rows.find("draws=0 sampled=0")!=rows.npos);
    CHECK(rows.find("/48/16 count=0 instances=1 first=0 base=0 start=0")!=rows.npos);
    CHECK(!check_overrides(d,get,queue,allocate,pass,data,pipeline,bind));
    CHECK(!check_outputs(d,get,queue,allocate,pass,targets,pipeline,bind));
    CHECK(!private_fixture::run(d,get,queue,allocate,pass,pipeline,bind));
    DestroyBuffer(d,data,nullptr);
    vkFreeMemory(d,memory,nullptr);
    std::cout<<"Pass-end arguments: two indexed records, zero batch, GPU vertex count, discarded recording ignored\n";
    return 0;
}
}
