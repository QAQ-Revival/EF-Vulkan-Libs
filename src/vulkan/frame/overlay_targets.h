#pragma once
#include "script/scripts.h"
#include "vulkan/resources/images.h"
#include <unordered_map>

namespace ef::vk {
// One private image per script resource and acquired swapchain image.
// The slot fence covers all reads, including repeated presentations.
struct OverlayLayer {
    Texture color;
    VkFramebuffer framebuffer{};
    VkRenderPass clear{},load{};
    bool ready{};
    ~OverlayLayer();
    bool create(const View &target,uint64_t remaining);
};

struct OverlayTargets {
    // A null layer is a declared output that could not be allocated.
    // Its readers must never sample an older version or a blank substitute.
    struct Binding {OverlayLayer *layer{};};
    std::unordered_map<const Data *,Binding> bindings;
    std::vector<std::shared_ptr<OverlayLayer>> pool;
    void prepare(const std::vector<OverlayItem> &items);
    const Binding *find(const Data *key) const;
    bool publish(VkCommandBuffer cmd) const;
};
}
