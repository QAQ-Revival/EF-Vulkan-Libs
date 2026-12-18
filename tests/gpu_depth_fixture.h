#pragma once
#include "vulkan/hooks.h"
#include "vulkan/runtime_state.h"
#include "gpu_mesh_uv.h"

struct DepthFixture {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkRenderPass pass{};
    VkFramebuffer frame{};
    VkPipeline pure{},clipped{},faded{};
    MeshMaskFixture mesh;

    bool create(VkDevice d,const VkPhysicalDeviceMemoryProperties &mem,VkGraphicsPipelineCreateInfo info,
                VkShaderModule clip,VkShaderModule fade) {
        using namespace ef::vk;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType=VK_IMAGE_TYPE_2D;ci.format=VK_FORMAT_D32_SFLOAT;
        ci.extent={32,32,1};ci.mipLevels=1;ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
        ci.usage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (vkCreateImage(d,&ci,nullptr,&image)) return false;
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(d,image,&needs);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize=needs.size;
        while (allocation.memoryTypeIndex<mem.memoryTypeCount && !(needs.memoryTypeBits&(1u<<allocation.memoryTypeIndex)))
            ++allocation.memoryTypeIndex;
        if (vkAllocateMemory(d,&allocation,nullptr,&memory) || vkBindImageMemory(d,image,memory,0)) return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=image;vi.format=ci.format;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};
        if (vkCreateImageView(d,&vi,nullptr,&view)) return false;
        VkAttachmentDescription attachment{};
        attachment.format=ci.format;attachment.samples=ci.samples;
        attachment.loadOp=attachment.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp=attachment.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference ref{0,attachment.finalLayout};
        VkSubpassDescription sub{};
        sub.pDepthStencilAttachment=&ref;
        VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        ri.attachmentCount=1;ri.pAttachments=&attachment;ri.subpassCount=1;ri.pSubpasses=&sub;
        if (onCreateRenderPass(d,&ri,nullptr,&pass)) return false;
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.width=32;fi.height=32;fi.layers=1;fi.renderPass=pass;fi.attachmentCount=1;fi.pAttachments=&view;
        if (onCreateFramebuffer(d,&fi,nullptr,&frame)) return false;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable=depth.depthWriteEnable=true;depth.depthCompareOp=VK_COMPARE_OP_ALWAYS;
        info.pDepthStencilState=&depth;info.renderPass=pass;info.pColorBlendState=nullptr;
        VkPipelineShaderStageCreateInfo stages[]{info.pStages[0],info.pStages[1]};
        info.pStages=stages;info.stageCount=1;
        if (onCreateGraphicsPipelines(d,nullptr,1,&info,nullptr,&pure)) return false;
        stages[1].module=clip;info.stageCount=2;
        if (onCreateGraphicsPipelines(d,nullptr,1,&info,nullptr,&clipped)) return false;
        stages[1].module=fade;
        return onCreateGraphicsPipelines(d,nullptr,1,&info,nullptr,&faded)==VK_SUCCESS;
    }

    void record(VkCommandBuffer cmd,VkQueryPool qp,ef::u32 query,ef::u32 meshQuery,ef::u32 shadowQuery) {
        using namespace ef::vk;
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=pass;begin.framebuffer=frame;begin.renderArea.extent={32,32};
        onCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
        for (auto pipe:{pure,clipped}) {
            onCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
            vkCmdBeginQuery(cmd,qp,query,0);
            onCmdDrawIndexed(cmd,3,1,9,0,4);
            vkCmdEndQuery(cmd,qp,query++);
        }
        onCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,faded);
        for (ef::u32 i=0;i<3;++i) {
            vkCmdBeginQuery(cmd,qp,query,0);
            onCmdDrawIndexed(cmd,3,1,30,0,36+i);
            vkCmdEndQuery(cmd,qp,query++);
        }
        // The small fixture VS contains no skeleton. The declaration test
        // covers classification separately. Exercise the complete depth path
        // for both a vertex-only pass and a fragment with its own discard.
        for (ef::u32 i=0;i<4;++i) {
            const auto pipe=i==3?clipped:pure;
            auto &layout=rt->pipelines.at(pipe);
            layout.translucentShadow=true;
            onCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
            vkCmdBeginQuery(cmd,qp,shadowQuery,0);
            onCmdDrawIndexed(cmd,3,1,9,0,60+i);
            vkCmdEndQuery(cmd,qp,shadowQuery++);
            layout.translucentShadow=false;
        }
        mesh.draw(cmd,qp,meshQuery,true);
        vkCmdEndRenderPass(cmd);
        for (auto pipe:{pure,clipped}) {
            const auto &g=rt->pipelines.at(pipe);
            std::cout<<"Depth shader VS="<<g.vs.fingerprint<<" candidates="<<rt->desc.uvSources.count(g.vs.fingerprint)
                     <<" uv="<<g.vs.outputFormat[0]<<" eligible="<<g.masked.enabled[0]<<'\n';
        }
    }

    void release(VkDevice d) {
        using namespace ef::vk;
        mesh.release(d);
        onDestroyPipeline(d,pure,nullptr);
        onDestroyPipeline(d,clipped,nullptr);
        onDestroyPipeline(d,faded,nullptr);
        onDestroyFramebuffer(d,frame,nullptr);
        onDestroyRenderPass(d,pass,nullptr);
        vkDestroyImageView(d,view,nullptr);
        vkDestroyImage(d,image,nullptr);
        vkFreeMemory(d,memory,nullptr);
    }
};
