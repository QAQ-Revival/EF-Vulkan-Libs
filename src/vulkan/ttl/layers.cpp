#include "layers.h"
#include <algorithm>
#include <atomic>
#include <utility>

namespace ef::ttl {
struct LayerBudget {
    VkDevice device;
    PFN_vkGetDeviceProcAddr get;
    VkPhysicalDeviceMemoryProperties memory;
    VkDeviceSize limit,headroom=VK_WHOLE_SIZE;
    std::uint32_t layerLimit;
    // The recording owner may release a retired frame on a completion thread.
    std::atomic<VkDeviceSize> live{};
};

LayerPool::LayerPool(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceMemoryProperties &memory,
                     VkDeviceSize maxBytes,std::uint32_t layerLimit):budget(std::make_shared<LayerBudget>()) {
    budget->device=device;budget->get=get;budget->memory=memory;budget->limit=maxBytes;
    budget->layerLimit=std::min(layerLimit,maxPairs);
}

LayerPool::~LayerPool() {release();}
void LayerPool::release() {
    if (current) current->retired=true;
    current.reset();
}
VkDeviceSize LayerPool::residentBytes() const {return budget->live.load();}
void LayerPool::setHeadroom(VkDeviceSize available) {budget->headroom=available;}

VkDeviceSize LayerPool::nominalBytes(VkExtent2D extent,std::uint32_t calls) {
    const auto pixels=VkDeviceSize(extent.width)*extent.height;
    const auto stride=24u*std::min(calls,maxPairs);
    return stride && pixels>VK_WHOLE_SIZE/stride?VK_WHOLE_SIZE:pixels*stride;
}

std::shared_ptr<LayerFrame> LayerPool::begin(std::uint64_t frame,VkExtent2D extent) {
    if (!extent.width || !extent.height) {release();return {};}
    if (current && current->size.width==extent.width && current->size.height==extent.height) {
        if (current->frame==frame) return current;
        if (current.use_count()==1) {
            current->frame=frame;
            current->consumed();
            return current;
        }
    }
    release();
    current.reset(new LayerFrame(budget,frame,extent));
    return current;
}

LayerFrame::LayerFrame(std::shared_ptr<LayerBudget> owner,std::uint64_t id,VkExtent2D extent):
    budget(std::move(owner)),frame(id),size(extent) {}

LayerFrame::~LayerFrame() {
    for (auto &slot:slots) slot.reset();
    budget->live.fetch_sub(bytes);
}

VkResult LayerFrame::reserve(std::uint32_t calls) {
    if (retired) return VK_ERROR_INITIALIZATION_FAILED;
    const auto need=std::min(calls,maxPairs);
    if (need<=count) return VK_SUCCESS;
    if (need>budget->layerLimit) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    const auto available=std::min(budget->limit-budget->live.load(),budget->headroom);
    const auto minimum=LayerPool::nominalBytes(size,need-count);
    if (minimum==VK_WHOLE_SIZE || minimum>available) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    // Never publish a partial expansion. Actual image requirements can exceed
    // the nominal pixel footprint, particularly for small images.
    decltype(slots) staged;
    VkDeviceSize added=0;
    for (auto i=count;i<need;++i) {
        auto &slot=staged[i];
        slot=std::make_unique<Layer>();
        auto rc=slot->create(budget->device,budget->get,budget->memory,size,available-added);
        if (rc!=VK_SUCCESS) return rc;
        if (i+1==maxPairs) {
            rc=slot->prepareLoad();
            if (rc!=VK_SUCCESS) return rc;
        }
        added+=slot->bytes();
    }
    for (auto i=count;i<need;++i) {
        views[i]=staged[i]->samples();
        slots[i]=std::move(staged[i]);
    }
    count=need;bytes+=added;
    budget->live.fetch_add(added);
    if (budget->headroom!=VK_WHOLE_SIZE) budget->headroom-=added;
    return VK_SUCCESS;
}

VkResult LayerFrame::record(const Capture &capture,VkCommandBuffer cmd,VkDescriptorPool pool,
                            const CaptureDraw &draw) {
    if (!capture.validDraw(cmd,pool,draw)) return VK_ERROR_INITIALIZATION_FAILED;
    auto rc=reserve(used+1);
    if (rc!=VK_SUCCESS) return rc;
    const bool load=used==maxPairs;
    const auto index=load?maxPairs-1:used;
    rc=capture.recordLayer(cmd,pool,*slots[index],draw,load);
    if (rc==VK_SUCCESS && !load) ++used;
    return rc;
}
}
