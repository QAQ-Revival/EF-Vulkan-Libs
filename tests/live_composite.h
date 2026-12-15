#pragma once
#include "replay_batch.h"
#include "vulkan/ttl/live_device.h"
#include "vulkan/hooks.h"
#include "vulkan/runtime_state.h"
#include <cmath>

namespace ttl_test::batch {
// R11G11B10 uses unsigned five-bit exponents. These test colours are
// positive normal values or zero, all exactly representable on upload.
inline U packed(const Color &pixel) {
    auto bits=[](float v,U m) {
        if (!v) return 0u;
        int exp{};
        auto f=std::frexp(v,&exp)*2-1;
        return (U(exp+14)<<m)|U(f*float(1u<<m));
    };
    return bits(pixel[0],6)|(bits(pixel[1],6)<<11)|(bits(pixel[2],5)<<22);
}

inline float unpack(U word,U m) {
    const auto exp=word>>m;
    const auto divisor=1u<<m;
    return std::ldexp((exp?1.f:0.f)+float(word&(divisor-1))/float(divisor),int(exp?exp:1)-15);
}

struct LiveScene {
    Image colour;
    std::array<U,areaPixels> input{},read{};
    void upload(const Device &dev,Scene &scene) {
        colour.create(dev,VK_FORMAT_B10G11R11_UFLOAT_PACK32,1,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT,offsetof(TileImages::Contents,backdrop),screen);
        auto &t=scene.tiles;
        for (U i=0;i<areaPixels;++i) input[i]=packed(t.seed.backdrop[0][i]);
        std::memcpy(static_cast<unsigned char *>(t.mapped)+colour.region.bufferOffset,input.data(),sizeof(input));
        t.depth.upload(dev.cmd,t.staging,Images::depthLayout);
        colour.upload(dev.cmd,t.staging,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    void download(VkCommandBuffer cmd,const TileImages &t) {
        colour.barrier(cmd,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        auto copy=colour.region;
        copy.bufferOffset=sizeof(TileImages::Contents);
        vkCmdCopyImageToBuffer(cmd,colour.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,t.staging,1,&copy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
    }
    void check(const TileImages &t,bool success) {
        std::memcpy(read.data(),static_cast<const unsigned char *>(t.mapped)+sizeof(TileImages::Contents),sizeof(read));
        auto reference=success?expected(t.seed):t.seed.backdrop[0];
        U count=0;
        for (U i=0;i<read.size();++i) {
            if (read[i]!=input[i]) ++count;
            if (reference[i]==t.seed.backdrop[0][i]) CHECK(read[i]==input[i]);
            CHECK(std::abs(unpack(read[i]&2047,6)-reference[i][0])<=.015625f);
            CHECK(std::abs(unpack((read[i]>>11)&2047,6)-reference[i][1])<=.015625f);
            CHECK(std::abs(unpack(read[i]>>22,5)-reference[i][2])<=.03125f);
        }
        CHECK(count==(success?9:0));
        std::cout<<"R11G11B10 changed="<<count<<" preserved="<<areaPixels-count<<'\n';
    }
};

struct LiveRegistry {
    std::unique_ptr<vk::Runtime> runtime=std::make_unique<vk::Runtime>();
    vk::Loader previous=vk::api;
    LiveRegistry(Device &d) {
        vk::rt=runtime.get();
        vk::active=d.d;vk::track_meshes=true;
        runtime->device=d.d;runtime->physical=d.gpu;runtime->memory=d.memory;
        runtime->watchRestore=true;runtime->watchDepthCopy=true;
        runtime->transparency=std::make_shared<ttl::LiveDevice>(d.d,vkGetDeviceProcAddr,d.memory);
        vk::api.device=vkGetDeviceProcAddr;
#define INSTALL(name) vk::api.name=vk##name
        INSTALL(GetPhysicalDeviceFormatProperties);
        INSTALL(CreateBuffer);INSTALL(DestroyBuffer);INSTALL(GetBufferMemoryRequirements);
        INSTALL(AllocateMemory);INSTALL(FreeMemory);INSTALL(BindBufferMemory);INSTALL(MapMemory);INSTALL(UnmapMemory);
        INSTALL(CreateRenderPass);INSTALL(DestroyRenderPass);
        INSTALL(CreateFramebuffer);INSTALL(DestroyFramebuffer);
        INSTALL(CmdBeginRenderPass);INSTALL(CmdEndRenderPass);
#undef INSTALL
    }
    ~LiveRegistry() {
        while (!runtime->recordings.empty()) vk::reset_recording(runtime->recordings.begin()->first,true);
        runtime.reset();
        vk::rt=nullptr;vk::track_meshes=false;vk::active=nullptr;
        vk::api=previous;
    }
};
} // namespace ttl_test::batch
