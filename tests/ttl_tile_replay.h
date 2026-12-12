#pragma once
#include "ttl_tile_images.h"

namespace ttl_test {
inline void writeGeometry(const Inputs &inputs,U test,bool flip,VkRect2D area) {
    Data data;
    constexpr U sequence[12]={0,1,2, 3,4,5, 6,8,7, 9,11,10};
    std::copy_n(sequence,12,data.indices+3);
    constexpr U corners[6]={0,1,2,2,1,3};
    const auto rate=test<2?1.f:test==2?2.f:4.f;
    const auto shift=test==1?.5f:0.f;
    for (U i=0;i<12;++i) {
        const U corner=corners[i%6];
        const float x=float(area.offset.x)+(corner&1?float(area.extent.width):0.f);
        const float y=float(area.offset.y)+(corner&2?float(area.extent.height):0.f);
        const bool front=i<6;
        data.mesh[test][1+i]={x/4-1,flip?1-y/4:y/4-1,front?.75f:.5f,
            (x*rate-shift)/8,(y*rate-shift)/4,front?1.f:0.f,front?0.f:1.f};
    }
    void *p{};
    VK(vkMapMemory(inputs.d,inputs.memory,0,sizeof(data),0,&p));
    std::memcpy(p,&data,sizeof(data));
    vkUnmapMemory(inputs.d,inputs.memory);
}

template<class T> void testTiles(T &test) {
    const auto &dev=test.dev;
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(dev.gpu,&props);
    TileImages images;
    images.create(dev,test.pass);
    ef::ttl::LayerPool baseline(dev.d,vkGetDeviceProcAddr,dev.memory,64ull<<20);
    ef::ttl::LayerPool trimmed(dev.d,vkGetDeviceProcAddr,dev.memory,64ull<<20);
    const auto cmd=dev.cmd;
    tileFootprint(dev.d);
    struct Run {U index,n;VkRect2D area;};
    const Run runs[]={{0,5,areas[0]},{1,2,areas[1]},{2,3,areas[2]},
                      {3,1,areas[3]},{1,1,areas[1]},{0,3,{{1,1},{4,4}}}};
    U frameId=0;
    for (auto [index,n,area]:runs) {
        ++frameId;
        const bool flip=(index&1)!=0;
        const auto plan=Tile::plan(screen,area,original(flip),props.limits);
        CHECK(plan);
        const auto dims=plan->storage().extent;
        CHECK(dims.width*dims.height<areaPixels);
        writeGeometry(test.inputs,index,flip,area);
        VK(vkResetCommandPool(dev.d,dev.pool,0));
        VK(vkResetDescriptorPool(dev.d,test.pool,0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cmd,&begin));
        images.upload(cmd);
        auto full=baseline.begin(frameId,screen);
        auto cropped=trimmed.beginTiled(frameId,*plan);
        const ef::ttl::Sample scene{images.depth.views[0],Images::depthLayout};
        for (U pass=0;pass<2;++pass) {
            auto &frame=pass?*cropped:*full;
            auto draw=test.inputs.bind(cmd,test.images,index);
            draw.count=12;draw.flipViewport=flip;
            draw.cutout.view=test.images.colors.views[1];
            if (pass) {
                CHECK(frame.record(*test.capture,cmd,test.pool,draw)==VK_ERROR_FEATURE_NOT_PRESENT);
                draw.flipViewport=!flip;
                CHECK(frame.record(test.tiled,cmd,test.pool,draw)==VK_ERROR_FEATURE_NOT_PRESENT);
                draw.flipViewport=flip;
                CHECK(frame.samples().empty());
            }
            for (U j=0;j<n;++j) VK(frame.record(pass?test.tiled:*test.capture,cmd,test.pool,draw));
            if (pass) {
                auto moved=area;
                moved.offset.x-=1;
                auto different=Tile::plan(screen,moved,original(flip),props.limits);
                CHECK(different && !trimmed.beginTiled(frameId,*different));
                CHECK(trimmed.beginTiled(frameId,*plan)==cropped);
                CHECK(!trimmed.begin(frameId,screen));
            }
            VkRenderPassBeginInfo output{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            output.renderPass=test.pass;output.framebuffer=images.fb[pass];output.renderArea.extent=screen;
            vkCmdBeginRenderPass(cmd,&output,VK_SUBPASS_CONTENTS_INLINE);
            VK(frame.compose(*test.compositor,cmd,test.pool,scene));
            vkCmdEndRenderPass(cmd);
            frame.consumed();
        }
        images.download(cmd);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(dev.queue,1,&submit,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(dev.queue));
        images.compare(index,std::min(n,ef::ttl::maxPairs),area);
    }
}
}
