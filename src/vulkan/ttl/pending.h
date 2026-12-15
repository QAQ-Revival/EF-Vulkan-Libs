#pragma once
#include "reserve.h"

namespace ef::ttl {
// One group belongs to the command buffer that recorded its opaque draws.
// The argument ranges stay enabled until the whole replacement is recorded.
struct Pending {
    VkCommandBuffer cmd{};
    std::uint64_t epoch{},litPass{},copyPass{};
    std::uint64_t copyRevision{};
    u32 frame{};
    Image colour,depth;
    VkImage colourImage{},depthImage{};
    VkImageView colourView{},depthView{};
    VkImageLayout colourLayout{},depthLayout{};
    std::uint64_t colourStamp{},depthStamp{};
    std::shared_ptr<LayerFrame> layers;
    std::vector<PreparedBatch::Ticket> tickets;
    std::vector<vk::Bound> fallback;
    struct SampledView {
        VkImage image{};
        uint64_t viewStamp{},imageStamp{},revision{};
    };
    std::map<VkImageView,SampledView> samples;
    bool retain(Sample image,uint64_t stamp,const vk::DescriptorState &bindings);
    bool current(const vk::DescriptorState &bindings) const noexcept;
    bool snapshot(VkDescriptorBufferInfo &buffer,uint64_t stamp,u32 offset) const;
    bool rejected{},litEnded{},submitted{};

    bool arm(vk::BatchDraw &draw,PreparedBatch::Ticket ticket);
    bool submit(const LiveBindings &live,const BatchTarget &target,const vk::Loader &api);
    void reject() noexcept {rejected=true;}
};
} // namespace ef::ttl
