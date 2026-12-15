#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "vulkan/ttl/pending.h"
#include <cstring>
#include <iostream>

using namespace ef;
using namespace ef::vk;
template<class T> T handle(uintptr_t id){return reinterpret_cast<T>(id);}
#define CHECK(x) do { if (!(x)) {std::cerr<<"line "<<__LINE__<<" "<<#x<<"\n";return 1;} }while(0)
int main() {
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();rt->device=handle<VkDevice>(1);
    active=rt->device;track_meshes=true;
    rt->watchDepthCopy=true;rt->setRestoreTracking(true);
    auto cmd=handle<VkCommandBuffer>(2);
    auto &s=rt->commands[cmd];
    auto &r=rt->recordings[cmd];
    s.restore.epoch=1;
    auto &job=r.pending;
    job=std::make_shared<ttl::Pending>();
    job->cmd=cmd;job->epoch=1;job->frame=rt->frame;job->litPass=1;
    job->colourImage=handle<VkImage>(3);job->depthImage=handle<VkImage>(4);
    job->colourLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    job->depthLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    job->depthView=handle<VkImageView>(5);
    job->colour={11,0,0,8,8,26};job->depth={12,0,0,8,8,40};
    job->litEnded=true;

    auto image=handle<VkImage>(6);
    auto view=handle<VkImageView>(7);
    auto &d=rt->desc;
    auto &im=d.images[image];
    im.serial=42;im.revision=2;
    d.imageViews[view]={image,28,0,77,0,1,1,{}};
    ttl::Sample src{view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    CHECK(!job->retain(src,77,d));
    im.sampledUpload=true;
    CHECK(!job->retain(src,76,d) && !job->retain({view,VK_IMAGE_LAYOUT_GENERAL},77,d));
    CHECK(job->retain(src,77,d) && job->current(d));
    im.revision++;
    CHECK(!job->current(d));
    im.revision--;
    d.imageViews[view].serial++;
    CHECK(!job->current(d));
    d.imageViews[view].serial--;
    CHECK(job->current(d));

    const auto origin=handle<VkBuffer>(8);
    auto memory=handle<VkDeviceMemory>(9);
    Bytes bytes(1024),page(1024);
    bytes[544]=19;
    auto &region=rt->buffers[origin];
    region.memory=memory;region.serial=78;region.size=bytes.size();region.offset=16;
    rt->mapped[memory]={bytes.data(),0,bytes.size()};
    auto &upload=r.pages.emplace_back();
    upload.buffer=handle<VkBuffer>(10);upload.memory=handle<VkDeviceMemory>(11);
    upload.ptr=page.data();upload.capacity=page.size();
    VkDescriptorBufferInfo cb{origin,16,128};
    CHECK(!job->snapshot(cb,79,512) && !job->snapshot(cb,78,950));
    region.gpuWritable=true;
    CHECK(!job->snapshot(cb,78,512) && upload.used==0);
    region.gpuWritable=false;
    CHECK(job->snapshot(cb,78,512) && cb.buffer==upload.buffer && page[cb.offset]==19);
    bytes[544]=65;
    CHECK(page[cb.offset]==19);

    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.image=job->depthImage;barrier.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};
    barrier.oldLayout=job->depthLayout;barrier.newLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    auto next=[](VkCommandBuffer,VkPipelineStageFlags,VkPipelineStageFlags,VkDependencyFlags,
        u32,const VkMemoryBarrier *,u32,const VkBufferMemoryBarrier *,u32,const VkImageMemoryBarrier *){};
    onCmdPipelineBarrier(next,cmd,0,0,0,0,nullptr,0,nullptr,1,&barrier);
    CHECK(!job->rejected && job->depthLayout==barrier.newLayout);
    s.passScope.serial=2;s.passScope.direct=true;s.passScope.area={{0,0},{8,8}};
    mark_copy(cmd,s,{nullptr,job->depthView,job->depthLayout});
    CHECK(job->copyPass==2 && !job->rejected);
    barrier.image=image;
    onCmdPipelineBarrier(next,cmd,0,0,0,0,nullptr,0,nullptr,1,&barrier);
    CHECK(job->rejected);
    job->fallback.push_back({upload.buffer,256});
    finish_pass(cmd);
    CHECK(!r.pending && rt->metrics.ttlKept==1 && rt->metrics.ttlCommitted==0);
    r.pending=std::make_shared<ttl::Pending>();
    r.pending->fallback.push_back({upload.buffer,256});
    reset_recording(cmd,false);
    CHECK(!r.pending && !upload.used && rt->metrics.ttlKept==2);
    active=nullptr;track_meshes=false;rt=nullptr;
}
