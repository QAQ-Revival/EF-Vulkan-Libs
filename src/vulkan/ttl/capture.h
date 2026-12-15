#pragma once
#include "vulkan/ttl/compositor.h"

namespace ef::ttl {
// Fragment-only extra layout: UBO 0, sampled images 1 / 2 / 3, like fxLayout.
// Bind valid white views for disabled inputs. Bit 0 enables the opacity map,
// bit 1 repeats native cutout in the alpha pass for coincident fragments.
struct alignas(16) MaskParams {
    float alpha=1;
    std::uint32_t channel{},invert{},flags{};
    static constexpr std::uint32_t masked=1,cutout=2;
};
static_assert(sizeof(MaskParams)==16);
struct MaskCode {
    std::vector<std::uint32_t> words;
    std::uint32_t set{};
    bool compile(std::uint32_t extraSet,unsigned uvComponents,std::string &error);
};

// The caller supplies the effective input layout after stride and wide-index
// adjustments. Both stages must be compatible with the extended layout.
struct CaptureRecipe {
    VkPipelineShaderStageCreateInfo vertex{},lit{};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkFrontFace front=VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineLayout layout{};
    VkDescriptorSetLayout extras{};
};

struct CaptureDraw {
    std::uint32_t count{},first{};
    std::int32_t base{};
    std::uint32_t instances=1,start{};
    VkDescriptorBufferInfo params{}; // Aligned, immutable MaskParams slice.
    Sample mask,cutout;
    VkDescriptorSet litExtras{}; // Optional original emission/rain set. Preserve cutout at binding 2.
    bool flipViewport{};
};

class Layer {
    friend class Capture;
    friend class LayerFrame;
    friend class PreparedBatch;
    struct State;
    std::unique_ptr<State> state;
    VkResult prepareLoad();
    void releaseLoad() noexcept;
    bool complete(VkDevice device,VkExtent2D extent,bool archive,bool load) const noexcept;
    VkResult storage(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceMemoryProperties &memory,
                     VkExtent2D extent,VkDeviceSize maxBytes,VkImageUsageFlags transfer);
    void archive(VkCommandBuffer cmd,const Layer &destination,VkRect2D area) const;
public:
    Layer();
    ~Layer();
    VkResult create(VkDevice device,PFN_vkGetDeviceProcAddr get,
                    const VkPhysicalDeviceMemoryProperties &memory,VkExtent2D extent,
                    VkDeviceSize maxBytes=VK_WHOLE_SIZE);
    VkDeviceSize bytes() const;
    Pair samples() const;
};

class Capture {
    friend class LayerFrame;
    friend class PreparedBatch;
    struct State;
    std::unique_ptr<State> state;
    bool acceptsTile(const Tile &tile,const CaptureDraw &draw) const;
    bool validDraw(VkCommandBuffer cmd,VkDescriptorPool pool,const CaptureDraw &draw) const;
    bool ready(VkDevice device,const CaptureDraw &draw,const Tile *tile) const noexcept;
    VkResult prepareMask(VkDescriptorPool pool,const CaptureDraw &draw,VkDescriptorSet &set) const;
    void emit(VkCommandBuffer cmd,VkDescriptorSet opacity,const Layer &output,const CaptureDraw &draw,
              bool load,const Tile *tile,const Layer *archive) const noexcept;
    VkResult recordLayer(VkCommandBuffer cmd,VkDescriptorPool pool,const Layer &output,
                         const CaptureDraw &draw,bool load,const Tile *tile=nullptr,const Layer *archive=nullptr) const;
public:
    Capture();
    ~Capture();
    VkResult create(const Layer &compatible,const CaptureRecipe &recipe,
                    const MaskCode &mask,VkPipelineCache cache=VK_NULL_HANDLE);
    // Leave recipe.lit empty. Create the module from the exact verified words.
    VkResult createTiled(const Layer &compatible,CaptureRecipe recipe,const MaskCode &mask,
                         std::span<const std::uint32_t> lit,VkPipelineCache cache=VK_NULL_HANDLE);
    // Outside a render pass, with IB, VB, base sets and vertex constants bound.
    // Each call clears both faces and leaves them ready for the compositor.
    VkResult record(VkCommandBuffer cmd,VkDescriptorPool pool,
                    const Layer &output,const CaptureDraw &draw) const;
};
}
