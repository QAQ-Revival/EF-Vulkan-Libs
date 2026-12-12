#pragma once
#include "ttl_capture_inputs.h"
#include "vulkan/ttl/layers.h"

namespace ttl_test {
using ef::ttl::LayerPool;
using ef::ttl::LayerFrame;
constexpr VkExtent2D uhd{3840,2160};

inline void checkLimits() {
    CHECK(LayerPool::nominalBytes(uhd,0)==0);
    CHECK(LayerPool::nominalBytes(uhd,1)==199065600);
    CHECK(LayerPool::nominalBytes(uhd,5)==796262400);
    CHECK(LayerPool::nominalBytes({UINT32_MAX,UINT32_MAX},4)==VK_WHOLE_SIZE);
    LayerPool limited(nullptr,nullptr,{},512ull<<20);
    auto frame=limited.begin(1,uhd);
    CHECK(frame->reserve(4)==VK_ERROR_OUT_OF_DEVICE_MEMORY && !frame->allocated());
    LayerPool capped(nullptr,nullptr,{},VK_WHOLE_SIZE,2);
    CHECK(capped.begin(1,extent)->reserve(3)==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    CHECK(!capped.begin(2,{}));
}

// Query the real device's image requirements without allocating 4K backing memory.
inline void checkFootprint(VkDevice device) {
    auto query=[&](VkFormat fmt,U layers,VkExtent2D area) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType=VK_IMAGE_TYPE_2D;info.format=fmt;info.mipLevels=1;info.arrayLayers=layers;
        info.extent={area.width,area.height,1};info.samples=VK_SAMPLE_COUNT_1_BIT;
        info.usage=VK_IMAGE_USAGE_SAMPLED_BIT|(fmt==VK_FORMAT_D32_SFLOAT?
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        VkImage image{};
        VK(vkCreateImage(device,&info,nullptr,&image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device,image,&req);
        vkDestroyImage(device,image,nullptr);
        return req.size;
    };
    const auto color=query(VK_FORMAT_R16G16B16A16_SFLOAT,2,uhd);
    const auto depth=query(VK_FORMAT_D32_SFLOAT,2,uhd);
    const auto neutral=query(VK_FORMAT_R8G8_UNORM,1,uhd);
    const auto half=query(VK_FORMAT_R16G16B16A16_SFLOAT,2,{1920,1080})+query(VK_FORMAT_D32_SFLOAT,2,{1920,1080});
    std::cout<<"4K colorBytes="<<color<<" depthBytes="<<depth<<" fourPairBytes="<<(color+depth)*4
             <<" optionalRG8="<<neutral<<" croppedFourPairBytes="<<half*4<<'\n';
}

struct ReuseInputs {
    static constexpr float z[pixels]={.25f,.625f,.75f,.8125f,.875f,.9375f,.96875f,1.f};
    static constexpr Color background{0,0,1,.625f};
    static void write(const Inputs &input,const Images &images) {
        Data data;
        constexpr float alpha[]={1,.5f,.75f,.25f};
        constexpr float front[]={.125f,.75f,.375f,.9375f};
        constexpr float back[]={.125f,.625f,.875f,.25f};
        for (U i=0;i<4;++i) {
            data.params[i].value={alpha[i],0,0,0};
            for (U v=0;v<3;++v) {
                auto &a=data.mesh[i][1+v],&b=data.mesh[i][4+v];
                a.z=front[i];a.r=i==1?1.f:0.f;a.g=i==1?0.f:1.f;
                b.z=back[i];b.r=i==1?0.f:1.f;b.g=i==3?0.f:1.f;
            }
        }
        void *dst{};
        VK(vkMapMemory(input.d,input.memory,0,sizeof(data),0,&dst));
        std::memcpy(dst,&data,sizeof(data));
        vkUnmapMemory(input.d,input.memory);
        auto upload=Data::scene();
        std::copy_n(z,pixels,upload.z.back().begin());
        for (auto &frame:upload.background) frame.fill(background);
        std::memcpy(images.mapped,&upload,sizeof(upload));
    }

    static void verify(const Images::Result &result,bool nextFrame) {
        for (U i=0;i<4;++i) for (U p=0;p<pixels;++p) {
            auto expected=background;
            auto apply=[&](float depth,float r,float g,float alpha) {
                if (depth<z[p]) return;
                expected[0]=r*alpha+expected[0]*(1-alpha);
                expected[1]=g*alpha+expected[1]*(1-alpha);
                expected[2]*=1-alpha;
            };
            // The first three calls are behind the opaque scene. Only the
            // retained fourth pair contributes to these three snapshots.
            if (!nextFrame && i==1) {apply(.625f,0,1,.5f);apply(.75f,1,0,.5f);}
            if (!nextFrame && i==2) {apply(.75f,1,0,.5f);apply(.875f,1,1,.75f);}
            if (!nextFrame && i==3) {apply(.875f,1,1,.75f);apply(.9375f,0,1,.25f);}
            CHECK(result[i][p]==expected);
        }
    }
};

template<class T> void checkReuse(T &test) {
    auto &dev=test.dev;
    auto &images=test.images;
    const auto cmd=dev.cmd;
    checkFootprint(dev.d);
    ReuseInputs::write(test.inputs,images);
    LayerPool cache(dev.d,vkGetDeviceProcAddr,dev.memory,64ull<<20);
    auto begin=[&] {
        VK(vkResetCommandPool(dev.d,dev.pool,0));
        VK(vkResetDescriptorPool(dev.d,test.pool,0));
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cmd,&start));
        test.inputs.upload(cmd);images.upload(cmd);
    };
    auto capture=[&](LayerFrame &frame,U i) {
        auto draw=test.inputs.bind(cmd,images,i);
        draw.cutout.view=images.colors.views[1];draw.count=6;
        VK(frame.record(*test.capture,cmd,test.pool,draw));
    };
    auto compose=[&](const LayerFrame &frame,U i) {
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass=test.pass;pass.framebuffer=test.targets[i];pass.renderArea.extent=extent;
        vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        VK(test.compositor->record(cmd,test.pool,extent,frame.samples(),{images.depths.views.back(),Images::depthLayout}));
        vkCmdEndRenderPass(cmd);
    };
    auto finish=[&](bool next) {
        images.download(cmd);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount=1;info.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(dev.queue,1,&info,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(dev.queue));
        ReuseInputs::verify(images.read(),next);
    };

    begin();
    auto resized=cache.begin(1,{2,1});
    CHECK(!resized->allocated() && !resized->compatible());
    capture(*resized,1);
    auto frame=cache.begin(1,extent);
    CHECK(frame->samples().empty() && !frame->allocated());
    CHECK(frame->record(*test.capture,cmd,test.pool,{})==VK_ERROR_INITIALIZATION_FAILED && !frame->allocated());
    CHECK(resized->reserve(1)==VK_ERROR_INITIALIZATION_FAILED);
    for (U i=0;i<3;++i) {
        capture(*frame,0);
        CHECK(frame->allocated()==i+1 && frame->samples().size()==i+1);
    }
    CHECK(cache.begin(1,extent)==frame);
    CHECK(frame->samples()[0].front.depth.view!=resized->samples()[0].front.depth.view);
    compose(*frame,0);
    capture(*frame,1);
    CHECK(frame->samples().size()==4 && frame->allocated()==4);
    const auto pair=frame->samples()[3];
    const auto bytes=frame->allocatedBytes();
    CHECK(cache.residentBytes()==bytes+resized->allocatedBytes());
    compose(*frame,1);
    cache.setHeadroom(0);
    capture(*frame,2);
    capture(*frame,0); // Immediate second LOAD with no intervening shader read.
    compose(*frame,2);
    capture(*frame,3);
    CHECK(frame->samples()[3].back.depth.view==pair.back.depth.view && frame->allocatedBytes()==bytes);
    compose(*frame,3);
    frame->consumed();
    CHECK(frame->samples().empty());
    capture(*frame,1); // A fresh group in the same frame starts at slot 0.
    CHECK(frame->samples().size()==1 && frame->allocated()==4);
    // Leave it unconsumed. A different frame must still reset the active count.
    finish(false);
    resized.reset();frame.reset();
    CHECK(cache.residentBytes()==bytes);

    begin();
    frame=cache.begin(2,extent);
    CHECK(frame->samples().empty() && frame->allocated()==4);
    for (U i=0;i<4;++i) {capture(*frame,0);compose(*frame,i);}
    CHECK(frame->samples()[3].front.litOpacity.view==pair.front.litOpacity.view);
    auto pinned=cache.begin(3,extent); // Older commands still own their views.
    CHECK(!pinned->allocated() && pinned->reserve(1)==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    cache.setHeadroom(VK_WHOLE_SIZE);
    capture(*pinned,1);
    const auto one=pinned->allocatedBytes();
    CHECK(cache.residentBytes()==bytes+one);
    CHECK(pinned->samples()[0].front.depth.view!=frame->samples()[0].front.depth.view);
    cache.setHeadroom(one+one/2);
    CHECK(pinned->reserve(3)==VK_ERROR_OUT_OF_DEVICE_MEMORY && pinned->allocated()==1);
    CHECK(cache.residentBytes()==bytes+one);
    finish(true);
    frame.reset();
    CHECK(cache.residentBytes()==one);
    cache.release();
    CHECK(cache.residentBytes()==one);
    pinned.reset();
    CHECK(!cache.residentBytes());
    std::cout<<"reusePixels=64 alphaPreserved=64 fourthPairRetained=1 resizeAndRetirement=ok\n";
}
}
