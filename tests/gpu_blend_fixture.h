#pragma once
#include "glow_fixture.h"
#include "vulkan/hooks.h"
#include <fstream>
#include <iomanip>

struct BlendFixture:GlowFixture {
    static void write(uint32_t hash) {
        std::ofstream("gpu-case/Mods/blend.ini")<<"namespace=blend\n[TextureOverrideOpacity]\nhash="
            <<std::hex<<std::setfill('0')<<std::setw(8)<<hash<<R"(
match_first_index=30
match_index_count=3
match_first_instance=39
handling=skip
$weight=0.25
run=CustomShaderOpacity
$weight=0.75
run=CustomShaderOpacity
[CustomShaderOpacity]
blend=ADD BLEND_FACTOR INV_BLEND_FACTOR
blend_factor[0]=$weight
blend_factor[1]=$weight
blend_factor[2]=$weight
blend_factor[3]=$weight
drawindexed=3,30,0
)";
    }

    static void draw(VkCommandBuffer cmd,const VkRenderPassBeginInfo &pass,VkPipeline pipe) {
        // Include the implicit layout transitions at the next pass begin,
        // after the first colour was copied and the second was stored.
        VkMemoryBarrier reuse{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        reuse.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        reuse.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&reuse,0,nullptr,0,nullptr);
        ef::vk::onCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        ef::vk::onCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
        VkClearAttachment clear{};
        clear.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        VkClearRect rect{pass.renderArea,0,1};
        vkCmdClearAttachments(cmd,1,&clear,1,&rect);
        ef::vk::onCmdDrawIndexed(cmd,3,1,30,0,39);
        vkCmdEndRenderPass(cmd);
    }

    bool check(VkDevice d) {
        void *p{};
        if (vkMapMemory(d,memory,0,32,0,&p)) return false;
        const auto *rgba=static_cast<const unsigned char *>(p);
        std::cout<<"Blended RGB "<<int(rgba[0])<<" "<<int(rgba[1])<<" "<<int(rgba[2])<<" alpha "<<int(rgba[3])<<"\n";
        bool ok=true;
        // White over black, first at 1/4 then 3/4, yields 13/16.
        for (unsigned i=0;i<32;++i)
            ok&=i%4==3?rgba[i]==64:rgba[i]>=206 && rgba[i]<=208;
        vkUnmapMemory(d,memory);
        vkDestroyBuffer(d,buffer,nullptr);
        vkFreeMemory(d,memory,nullptr);
        return ok;
    }
};
