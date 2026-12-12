#pragma once
#include "ttl_tiles.h"

namespace ttl_test {
constexpr U areaPixels=screen.width*screen.height;
using TileImage=std::array<Color,areaPixels>;
using Outputs=std::array<TileImage,2>;
struct TileImages {
    struct Contents {
        std::array<float,areaPixels> depth{};
        Outputs backdrop{};
        Contents() {
            constexpr float z[]={0,.5f,.625f,.75f,.875f};
            for (U i=0;i<areaPixels;++i) {
                const auto x=i%screen.width,y=i/screen.width;
                depth[i]=z[(x+2*y)%std::size(z)];
                for (auto &bg:backdrop) bg[i]={float(x)/8,float(y)/8,.75f,.625f};
            }
        }
    } seed;
    VkDevice d{};
    VkBuffer staging{};
    VkDeviceMemory memory{};
    void *mapped{};
    Image depth,color;
    VkFramebuffer fb[2]{};

    void create(const Device &dev,VkRenderPass pass) {
        d=dev.d;
        VkBufferCreateInfo buf{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buf.size=sizeof(Contents)+sizeof(Outputs);
        buf.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateBuffer(d,&buf,nullptr,&staging));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,staging,&req);
        memory=dev.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK(vkBindBufferMemory(d,staging,memory,0));
        VK(vkMapMemory(d,memory,0,buf.size,0,&mapped));
        std::memcpy(mapped,&seed,sizeof(seed));
        depth.create(dev,VK_FORMAT_D32_SFLOAT,1,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                     VK_IMAGE_ASPECT_DEPTH_BIT,0,screen);
        color.create(dev,Images::outputFormat,2,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT,offsetof(Contents,backdrop),screen);
        for (U i=0;i<2;++i) {
            VkFramebufferCreateInfo target{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            target.renderPass=pass;target.width=screen.width;target.height=screen.height;target.layers=1;
            target.attachmentCount=1;target.pAttachments=&color.views[i];
            VK(vkCreateFramebuffer(d,&target,nullptr,&fb[i]));
        }
    }
    void upload(VkCommandBuffer cmd) const {
        depth.upload(cmd,staging,Images::depthLayout);
        color.upload(cmd,staging,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    void download(VkCommandBuffer cmd) const {
        color.barrier(cmd,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        auto region=color.region;
        region.bufferOffset=sizeof(Contents);
        vkCmdCopyImageToBuffer(cmd,color.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,staging,1,&region);
        VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        b.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;b.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&b,0,nullptr,0,nullptr);
    }
    void compare(U test,U pairsUsed,VkRect2D box) const {
        Outputs values{};
        std::memcpy(&values,static_cast<unsigned char *>(mapped)+sizeof(Contents),sizeof(values));
        U changed=0,mismatches=0;
        float cpuMax=0,gpuMax=0;
        for (U i=0;i<areaPixels;++i) {
            const auto x=i%screen.width,y=i/screen.width;
            const bool inside=x-U(box.offset.x)<box.extent.width && y-U(box.offset.y)<box.extent.height;
            auto expected=seed.backdrop[0][i];
            if (inside) {
                const float alpha=test==2?float(1+2*(x%4)+y%2)/8:Data::expectedAlpha(test,x,y);
                auto apply=[&](float z,U channel) {
                    if (z<seed.depth[i]) return;
                    for (U j=0;j<pairsUsed;++j)
                        for (U c=0;c<3;++c) expected[c]=expected[c]*(1-alpha)+(c==channel?alpha:0);
                };
                apply(.5f,1);apply(.75f,0);
            }
            const auto &full=values[0][i],&tile=values[1][i];
            if (std::memcmp(full.data(),tile.data(),sizeof(Color))!=0) {
                if (!mismatches++) std::cerr<<"tile mismatch case="<<test<<" x="<<x<<" y="<<y
                   <<" full="<<full[0]<<","<<full[1]<<","<<full[2]<<" tile="<<tile[0]<<","<<tile[1]<<","<<tile[2]<<'\n';
            }
            if (tile!=seed.backdrop[0][i]) {CHECK(inside);++changed;}
            CHECK(tile[3]==expected[3]);
            for (U c=0;c<3;++c) {
                CHECK(std::isfinite(tile[c]));
                cpuMax=std::max(cpuMax,std::abs(tile[c]-expected[c]));
                gpuMax=std::max(gpuMax,std::abs(full[c]-tile[c]));
            }
        }
        CHECK(changed);
        std::cout<<"tileCase="<<test<<" pairs="<<pairsUsed<<" compared="<<areaPixels<<" changed="<<changed
                 <<" cpuMax="<<cpuMax<<" gpuMax="<<gpuMax<<" mismatches="<<mismatches<<'\n';
        // Ideal UV interpolation on the CPU cannot model raster rounding at
        // an RGBA16F boundary. Full and tiled GPU output above must be bit exact.
        CHECK(cpuMax<1.f/1024);
        CHECK(mismatches==0);
    }
    ~TileImages() {
        for (auto target:fb) if (target) vkDestroyFramebuffer(d,target,nullptr);
        if (mapped) vkUnmapMemory(d,memory);
        if (staging) vkDestroyBuffer(d,staging,nullptr);
        if (memory) vkFreeMemory(d,memory,nullptr);
    }
};
}
