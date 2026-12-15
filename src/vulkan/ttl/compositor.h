#pragma once
#include "tile.h"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

namespace ef::ttl {
inline constexpr std::uint32_t maxPairs=4;
inline constexpr std::uint32_t descriptorsPerDraw=4*maxPairs+1;

struct Sample {
    VkImageView view{};
    VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
};
struct Face { Sample litOpacity,depth; };
struct Pair { Face front,back; };

// Compile once outside command recording. The words can be shared between devices.
struct Shaders {
    std::vector<std::uint32_t> vertex,fragment;
    bool compile(std::string &error);
};

// One pipeline for a compatible single-sample, single-colour subpass.
// Destroy only after the last use completes, before destroying its device.
class Compositor {
    friend class LayerFrame;
    friend class PreparedBatch;
    struct State;
    std::unique_ptr<State> state;
    Compositor();
    bool ready(VkDevice device,VkRenderPass pass,std::uint32_t subpass,Sample depth) const noexcept;
    VkResult prepareSet(VkDescriptorPool pool,std::span<const Pair> layers,Sample sceneDepth,VkDescriptorSet &set) const;
    void emit(VkCommandBuffer cmd,VkDescriptorSet set,VkExtent2D extent,std::uint32_t pairs,
              const Tile *tile) const noexcept;
    VkResult compose(VkCommandBuffer cmd,VkDescriptorPool pool,VkExtent2D screen,
                     std::span<const Pair> layers,Sample sceneDepth,const Tile *tile) const;
public:
    ~Compositor();
    Compositor(const Compositor &)=delete;
    Compositor &operator=(const Compositor &)=delete;
    static VkResult create(std::unique_ptr<Compositor> &output,VkDevice device,
        PFN_vkGetDeviceProcAddr get,VkRenderPass pass,std::uint32_t subpass,
        const Shaders &shaders,VkPipelineCache cache=VK_NULL_HANDLE);

    // Call inside the compatible subpass with a LOADed scene colour attachment.
    // All inputs are readable, distinct from the destination and share its extent.
    // One set is allocated from pool per call. Keep the pool and views alive
    // until completion. Rebind subsequent state, including viewport and scissor.
    VkResult record(VkCommandBuffer cmd,VkDescriptorPool pool,VkExtent2D extent,
        std::span<const Pair> layers,Sample sceneDepth) const;
};
}
