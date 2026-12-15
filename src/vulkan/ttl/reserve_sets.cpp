#include "reserve.h"
#include <algorithm>

namespace ef::ttl {
VkResult PreparedBatch::allocate(const vk::Loader &api) {
    const auto calls=u32(entries.size());
    pairs=std::min(calls,maxPairs);
    const auto old=frame->allocated();
    auto result=frame->reserve(calls);
    if (result!=VK_SUCCESS) return result;
    // Roll back only the new layers. Older leases and descriptor pools
    // already referenced elsewhere in this recording are never reset here.
    struct Pending {
        PreparedBatch &job;
        const vk::Loader &api;
        u32 count;
        bool done=false;
        ~Pending() {
            if (!done) {
                if (job.pool) api.DestroyDescriptorPool(job.target.device,job.pool,nullptr);
                job.frame->rollback(count);
            }
        }
    } guard{*this,api,old};

    const auto *area=tile();
    const auto extent=area?area->workspace():frame->size;
    std::array<Pair,maxPairs> views{};
    for (u32 i=0;i<calls;++i) {
        auto &step=entries[i].step;
        step=frame->step(i);
        if (!step.live || !step.live->complete(target.device,extent,false,step.load))
            return VK_ERROR_INITIALIZATION_FAILED;
        if (step.archive) {
            if (!area || !i || step.load ||
                !step.archive->complete(target.device,frame->size,true,false)) return VK_ERROR_INITIALIZATION_FAILED;
            views[i-1]=step.archive->samples();
        }
        if (!step.load) views[i]=step.live->samples();
    }
    for (u32 i=0;i<pairs;++i) for (const auto &face:{views[i].front,views[i].back}) {
        for (auto view:{face.litOpacity.view,face.depth.view})
            if (!view || view==target.depthView.view || view==target.colorView) return VK_ERROR_INITIALIZATION_FAILED;
    }

    const VkDescriptorPoolSize sizes[]={
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,calls},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,calls*3+descriptorsPerDraw}
    };
    VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    info.poolSizeCount=std::size(sizes);info.pPoolSizes=sizes;info.maxSets=calls+1;
    VkDescriptorPool created{};
    result=api.CreateDescriptorPool(target.device,&info,nullptr,&created);
    if (result!=VK_SUCCESS) return result;
    if (!created) return VK_ERROR_INITIALIZATION_FAILED;
    pool=created;
    for (auto &item:entries) {
        const auto &r=*item.replay;
        result=r.pipeline->capture->prepareMask(pool,r.draw,item.opacity);
        if (result!=VK_SUCCESS) return result;
        if (!item.opacity) return VK_ERROR_INITIALIZATION_FAILED;
    }
    result=target.compositor->prepareSet(pool,{views.data(),pairs},target.depthView,composite);
    if (result!=VK_SUCCESS) return result;
    if (!composite) return VK_ERROR_INITIALIZATION_FAILED;
    guard.done=true;
    return VK_SUCCESS;
}
}
