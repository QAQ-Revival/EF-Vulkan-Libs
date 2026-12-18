#pragma once
#include <vulkan/vulkan.h>
#include <fstream>
#include <iomanip>
#include <iostream>

// Run beside the existing ShaderRegex fixture on exactly the same pipeline.
// The right half has zero emission or fails a 254/255 alpha cutout,
// depending on the test mode. Both must preserve the existing pixel.
struct GlowFixture {
    VkBuffer buffer{};
    VkDeviceMemory memory{};

    static void write(uint32_t hash,bool combined) {
        uint32_t dds[39]{};
        dds[0]=0x20534444;dds[1]=124;dds[3]=1;dds[4]=2;dds[7]=1;dds[19]=32;
        dds[21]=0x30315844;dds[32]=28;dds[33]=3;dds[35]=1;
        dds[37]=0x800000ff;dds[38]=combined?0x800000ff:0x000000ff;
        std::ofstream("gpu-case/Mods/glow.dds",std::ios::binary).write(reinterpret_cast<char *>(dds),sizeof(dds));
        dds[37]=0xff000000;dds[38]=0xfe000000;
        std::ofstream("gpu-case/Mods/coverage.dds",std::ios::binary).write(reinterpret_cast<char *>(dds),sizeof(dds));
        std::ofstream("gpu-case/Mods/ef-vulkan.mod")
            <<"version=1\nrequires=base-textures, glow, cutout, camera-fade, translucent-draws\nentry=emission.ini\n";
        std::ofstream("gpu-case/Mods/emission.efvk")<<"[TextureOverrideEmit]\nhash="
            <<std::hex<<std::setfill('0')<<std::setw(8)<<hash<<R"(
match_first_index=9
match_index_count=3
if first_instance == 15
handling=skip
ib=ResourceTriangle
vb0=ResourcePosition
drawindexed=3,0,0
material.cutout=ResourceCoverage
material=effects
run=CustomShaderUnsupportedVS
endif
if first_instance >= 60 && first_instance < 64
handling=skip
ib=ResourceTriangle
if first_instance == 61
drawindexed.translucent=3,0,0,1,ResourceRed,0,1
elif first_instance == 62
drawindexed.translucent=3,0,0,1,ResourceRed,0,0
else
drawindexed.translucent=3,0,0,.5
endif
elif first_instance >= 20
handling=skip
ib=ResourceTriangle
material.no_fade=first_instance == 21 || first_instance == 22
if first_instance == 22
material.cutout=ResourceCoverage
material=effects
endif
drawindexed=3,0,0
endif
if first_instance == 3
handling=skip
material.glow=ResourceRed
material.hue=40*first_instance
material.intensity=0.5
)"<<(combined?"material.cutout=ResourceCoverage\n":"")<<R"(
material=effects
ib=ResourceTriangle
drawindexed=3,0,0
material=clear
endif
if first_instance == 4
handling=skip
material.cutout=ResourceCoverage
material=effects
ib=ResourceTriangle
drawindexed=3,0,0
endif
[ResourceCoverage]
filename=coverage.dds
[ResourcePosition]
filename=m.vb
stride=8
[CustomShaderUnsupportedVS]
vs=unsupported-vertex.hlsl
drawindexed=3,0,0
[ResourceTriangle]
filename=m.ib
format=R16_UINT
[ResourceRed]
filename=glow.dds
)";
        std::ofstream("gpu-case/Mods/unsupported-vertex.hlsl")<<R"(
float4 main(float4 incompatible : POSITION) : SV_Position {return incompatible;}
)";
    }

    bool record(VkDevice d,const VkPhysicalDeviceMemoryProperties &mem,VkCommandBuffer cmd,VkImage image) {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;bi.size=32;
        if (vkCreateBuffer(d,&bi,nullptr,&buffer)!=VK_SUCCESS) return false;
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,buffer,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (;ai.memoryTypeIndex<mem.memoryTypeCount;++ai.memoryTypeIndex)
            if ((req.memoryTypeBits&(1u<<ai.memoryTypeIndex)) &&
                (mem.memoryTypes[ai.memoryTypeIndex].propertyFlags&flags)==flags) break;
        if (ai.memoryTypeIndex==mem.memoryTypeCount || vkAllocateMemory(d,&ai,nullptr,&memory)!=VK_SUCCESS ||
            vkBindBufferMemory(d,buffer,memory,0)!=VK_SUCCESS) return false;
        VkImageMemoryBarrier read{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        read.srcQueueFamilyIndex=read.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        read.image=image;read.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        read.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        read.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        read.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        read.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,nullptr,0,nullptr,1,&read);
        VkBufferImageCopy row{};
        row.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        row.imageOffset={12,15,0};row.imageExtent={8,1,1};
        vkCmdCopyImageToBuffer(cmd,image,read.newLayout,buffer,1,&row);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
        return true;
    }

    bool check(VkDevice d) {
        void *p{};
        if (vkMapMemory(d,memory,0,32,0,&p)!=VK_SUCCESS) return false;
        const auto *rgba=static_cast<const unsigned char *>(p);
        std::cout<<"Native emission pixels";
        for (int i:{0,28}) for (int c=0;c<4;++c) std::cout<<' '<<int(rgba[i+c]);
        std::cout<<'\n';
        const bool ok=rgba[0]==0 && rgba[1]==64 && rgba[2]==0 && rgba[3]==64 &&
                      rgba[28]==255 && rgba[29]==255 && rgba[30]==255 && rgba[31]==64;
        vkUnmapMemory(d,memory);
        vkDestroyBuffer(d,buffer,nullptr);
        vkFreeMemory(d,memory,nullptr);
        return ok;
    }
};
