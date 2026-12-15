#pragma once
#include "capture.h"
#include <array>

namespace ef::ttl {
struct LayerBudget;

// A recording that references any of these views keeps a shared_ptr<LayerFrame>
// until it can no longer be submitted or executed. Record on one graphics queue.
class LayerFrame {
    friend class LayerPool;
    friend class PreparedBatch;
    struct Step {const Layer *live,*archive; bool load;};
    std::shared_ptr<LayerBudget> budget;
    std::array<std::unique_ptr<Layer>,maxPairs> slots;
    std::array<Pair,maxPairs> views{};
    std::uint64_t frame{};
    std::uint64_t revision{};
    VkExtent2D size{};
    std::optional<Tile> tile;
    VkDeviceSize bytes{};
    std::uint32_t count{},used{};
    bool retired{};
    Step step(std::uint32_t index) const noexcept;
    void rollback(std::uint32_t previousCount) noexcept;
    LayerFrame(std::shared_ptr<LayerBudget> owner,std::uint64_t id,VkExtent2D extent);
public:
    ~LayerFrame();
    // Total captures in this batch, not additional layers. Reserve the whole
    // batch before suppressing its opaque draws when the total is known.
    VkResult reserve(std::uint32_t calls);
    const Layer *compatible() const {return slots[0].get();}
    VkResult record(const Capture &capture,VkCommandBuffer cmd,VkDescriptorPool pool,
                    const CaptureDraw &draw);
    VkResult compose(const Compositor &compositor,VkCommandBuffer cmd,VkDescriptorPool pool,Sample sceneDepth) const;
    // Use compose() for a tile. Earlier pairs may use local coordinates while
    // the last pair always retains the original screen coordinates.
    std::span<const Pair> samples() const {return {views.data(),used};}
    std::uint32_t allocated() const {return count;}
    VkDeviceSize allocatedBytes() const {return bytes;}
    void consumed() noexcept {used=0;++revision;} // Successful composition or explicit abandonment.
};

class LayerPool {
    std::shared_ptr<LayerBudget> budget;
    std::shared_ptr<LayerFrame> current;
    std::shared_ptr<LayerFrame> select(std::uint64_t frame,VkExtent2D extent,std::optional<Tile> tile);
public:
    LayerPool(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceMemoryProperties &memory,
              VkDeviceSize maxBytes,std::uint32_t layerLimit=maxPairs);
    ~LayerPool();
    LayerPool(const LayerPool &)=delete;
    LayerPool &operator=(const LayerPool &)=delete;
    std::shared_ptr<LayerFrame> begin(std::uint64_t frame,VkExtent2D extent);
    std::shared_ptr<LayerFrame> beginTiled(std::uint64_t frame,const Tile &tile);
    void release();
    VkDeviceSize residentBytes() const;
    // Replace only on a fresh driver budget sample. Successful allocations
    // spend this allowance until refreshed, even if a retired slot is freed.
    void setHeadroom(VkDeviceSize available);
    static VkDeviceSize nominalBytes(VkExtent2D extent,std::uint32_t calls);
    static VkDeviceSize tileBytes(const Tile &tile,std::uint32_t calls);
};
}
