#pragma once
#include "replay.h"
#include "restore.h"
#include "sequence.h"

namespace ef::ttl {
// The caller owns the pass boundary and its barriers. At preparation time
// the target must already be complete, pinned and capable of loading colour.
// Both callbacks only record prevalidated commands. They must not allocate,
// re-enter the renderer or perform fallible work.
struct BatchTarget {
    using Boundary=void (*)(VkCommandBuffer,const BatchTarget &) noexcept;
    VkDevice device{};
    VkRenderPass pass{};
    VkFramebuffer framebuffer{};
    u32 subpass{};
    std::uint64_t frame{};
    VkRect2D area{};
    VkSampleCountFlagBits samples{};
    Image color,depth;
    VkImageView colorView{};
    Sample depthView{};
    std::shared_ptr<const Compositor> compositor;
    Pin lifetime; // pins pass, framebuffer, views, subresources and callback data
    Boundary enter{},leave{};
    bool same(const BatchTarget &other) const noexcept;
};

class PreparedBatch {
    struct Entry {
        std::shared_ptr<const Replay> replay;
        LayerFrame::Step step{};
        VkDescriptorSet opacity{};
    };
    std::vector<Entry> entries;
    BatchTarget target;
    std::shared_ptr<LayerFrame> frame;
    std::uint64_t revision{};
    vk::Loader commands{};
    Restore original;
    VkDescriptorPool pool{};
    VkDescriptorSet composite{};
    size_t pinIndex{},poolIndex{};
    u32 pairs{},overwritten{};
    bool submitted{};
    PreparedBatch()=default;
    const Tile *tile() const noexcept;
    bool validTarget() const noexcept;
    bool validTickets(VkCommandBuffer cmd,const vk::Recording &recording) const noexcept;
    VkResult allocate(const vk::Loader &api);
    bool submit(VkCommandBuffer cmd,const LiveBindings &live,const BatchTarget &current) noexcept;
public:
    using Ticket=std::weak_ptr<const Replay>;
    // Only the recording owns this plan. Callers cannot retain the batch
    // past command-pool reset or device destruction through this ticket.
    class Token {
        friend class PreparedBatch;
        std::weak_ptr<PreparedBatch> plan;
    public:
        bool expired() const noexcept {return plan.expired();}
        // Called under the same recording lock. False means zero commands emitted.
        // A successful call records the entire batch and restores graphics state.
        bool submit(VkCommandBuffer cmd,const LiveBindings &live,const BatchTarget &current) const noexcept {
            auto job=plan.lock();
            return job && job->submit(cmd,live,current);
        }
    };
    // Use a fresh, unconsumed group. The ordered tickets must belong to the
    // same recording and frame. All descriptor and layer allocation ends here.
    static VkResult prepare(Token &out,VkCommandBuffer cmd,const LiveBindings &live,
        std::span<const Ticket> tickets,const BatchTarget &target,const vk::Loader &api) noexcept;
};
}
