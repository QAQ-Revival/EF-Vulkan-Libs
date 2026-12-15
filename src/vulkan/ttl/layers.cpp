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

VkDeviceSize LayerPool::tileBytes(const Tile &tile,std::uint32_t calls) {
    if (!calls) return 0;
    return nominalBytes(tile.workspace(),1)+nominalBytes(tile.storage().extent,std::min(calls,maxPairs)-1);
}

std::shared_ptr<LayerFrame> LayerPool::begin(std::uint64_t frame,VkExtent2D extent) {
    return select(frame,extent,{});
}

std::shared_ptr<LayerFrame> LayerPool::beginTiled(std::uint64_t frame,const Tile &tile) {
    return select(frame,tile.storage().extent,tile);
}

std::shared_ptr<LayerFrame> LayerPool::select(std::uint64_t frame,VkExtent2D extent,std::optional<Tile> tile) {
    if (!extent.width || !extent.height) {release();return {};}
    // A pending group cannot change its screen-space origin, even if the
    // two rectangles have identical dimensions.
    if (current && current->frame==frame && current->used && current->tile!=tile) return {};
    const bool sameStorage=current && current->tile.has_value()==tile.has_value() &&
        (!tile || (current->tile->storage().offset.x==tile->storage().offset.x &&
                   current->tile->storage().offset.y==tile->storage().offset.y));
    if (sameStorage && current->size.width==extent.width && current->size.height==extent.height) {
        if (current->frame==frame && current->tile==tile) return current;
        if (current.use_count()==1) {
            current->frame=frame;
            current->tile=tile;
            current->consumed();
            return current;
        }
    }
    release();
    current.reset(new LayerFrame(budget,frame,extent));
    current->tile=tile;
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
    const bool archive=tile && tile->offset();
    const auto minimum=archive && !count?LayerPool::tileBytes(*tile,need):
        LayerPool::nominalBytes(size,need-count);
    if (minimum==VK_WHOLE_SIZE || minimum>available) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    // Never publish a partial expansion. Actual image requirements can exceed
    // the nominal pixel footprint, particularly for small images.
    decltype(slots) staged;
    VkDeviceSize added=0;
    for (auto i=count;i<need;++i) {
        auto &slot=staged[i];
        slot=std::make_unique<Layer>();
        VkImageUsageFlags transfer=0;
        if (archive) transfer=i?VK_IMAGE_USAGE_TRANSFER_DST_BIT:VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        const auto dimensions=archive && !i?tile->workspace():size;
        auto rc=slot->storage(budget->device,budget->get,budget->memory,dimensions,available-added,transfer);
        if (rc!=VK_SUCCESS) return rc;
        added+=slot->bytes();
    }
    if (need==maxPairs) {
        const auto last=archive?0:maxPairs-1;
        auto rc=(slots[last]?slots[last]:staged[last])->prepareLoad();
        if (rc!=VK_SUCCESS) return rc;
    }
    for (auto i=count;i<need;++i) {
        slots[i]=std::move(staged[i]);
    }
    count=need;bytes+=added;
    budget->live.fetch_add(added);
    if (budget->headroom!=VK_WHOLE_SIZE) budget->headroom-=added;
    return VK_SUCCESS;
}

void LayerFrame::rollback(std::uint32_t previousCount) noexcept {
    if (previousCount>=count) return;
    if (previousCount && count==maxPairs && tile && tile->offset()) slots[0]->releaseLoad();
    VkDeviceSize giveBack=0;
    while (count>previousCount) {
        auto &slot=slots[--count];
        giveBack+=slot->bytes();
        slot.reset();
    }
    bytes-=giveBack;
    budget->live.fetch_sub(giveBack);
    if (budget->headroom!=VK_WHOLE_SIZE) budget->headroom+=giveBack;
}

LayerFrame::Step LayerFrame::step(std::uint32_t index) const noexcept {
    const bool cropped=tile && tile->offset();
    const bool load=index>=maxPairs;
    const auto live=cropped?0:std::min(index,maxPairs-1);
    return {slots[live].get(),cropped && index && !load?slots[index].get():nullptr,load};
}

VkResult LayerFrame::record(const Capture &capture,VkCommandBuffer cmd,VkDescriptorPool pool,
                            const CaptureDraw &draw) {
    if (!capture.validDraw(cmd,pool,draw)) return VK_ERROR_INITIALIZATION_FAILED;
    if (tile && !capture.acceptsTile(*tile,draw)) return VK_ERROR_FEATURE_NOT_PRESENT;
    auto rc=reserve(used+1);
    if (rc!=VK_SUCCESS) return rc;
    const auto [live,previous,load]=step(used);
    rc=capture.recordLayer(cmd,pool,*live,draw,load,tile?&*tile:nullptr,previous);
    if (rc==VK_SUCCESS) {
        ++revision;
        if (!load) {
            if (previous) views[used-1]=previous->samples();
            views[used++]=live->samples();
        }
    }
    return rc;
}

VkResult LayerFrame::compose(const Compositor &compositor,VkCommandBuffer cmd,VkDescriptorPool pool,
                             Sample sceneDepth) const {
    if (!used || retired) return VK_ERROR_INITIALIZATION_FAILED;
    return compositor.compose(cmd,pool,tile?tile->screen():size,samples(),sceneDepth,tile?&*tile:nullptr);
}
}
