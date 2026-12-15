#pragma once
#include "vulkan/draw/packet.h"
#include "vulkan/draw/pipeline_recipe.h"
#include "vulkan/recording.h"
#include "vulkan/ttl/layers.h"
#include "sampler_cache.h"
#include <set>

namespace ef::ttl {
using Pin=std::shared_ptr<void>;

// The caller holds the registry lock only while freezing. No pointers to this
// context or to the game descriptor map survive preparation.
struct ReplayOwners {
    SamplerCache &samplers;
    const vk::DescriptorState &descriptors;
    const vk::Loader &api;
    Pending *pending{};
};

// Entries are supplied by the recording's allocator, for immutable versions
// only. The set owner includes its pool. Every referenced buffer and view
// needs its own keep-alive too. Unversioned game handles are not eligible.
struct ReplayResources {
    struct Buffer { VkDeviceSize bytes; Pin owner; bool frozenStorage{}; };
    struct Binding {
        VkDescriptorType type;
        VkDescriptorBufferInfo buffer{};
        Sample image{};
        VkSampler sampler{};
        std::uint64_t samplerStamp{};
        std::uint64_t resourceStamp{};
    };
    struct Set {
        VkPipelineLayout layout;
        u32 slot;
        Pin owner;
        std::map<u32,Binding> bindings; // Vulkan dynamic-offset order.
        VkDescriptorPool privatePool{};
        std::shared_ptr<vk::SetShape> shape;
    };
    VkCommandBuffer cmd{};
    VkExtent2D screen{};
    VkDescriptorPool pool{};
    Pin poolOwner;
    VkDeviceSize uniformAlignment{},storageAlignment{};
    std::unordered_map<VkBuffer,Buffer> buffers;
    std::set<std::tuple<VkBuffer,VkDeviceSize,VkDeviceSize>> storageUploads;
    std::unordered_map<VkImageView,Pin> images;
    std::unordered_map<VkSampler,Pin> samplers;
    std::unordered_map<VkDescriptorSet,Set> sets;
    std::map<std::pair<VkBuffer,VkDeviceSize>,MaskParams> opacity;
    // Pass either a real immutable set owner or a pool from this Recording.
    bool rememberSet(VkDescriptorSet set,VkPipelineLayout layout,u32 slot,const vk::GameSet &source,
        std::span<const vk::Recording::Replacement> updates,VkDescriptorPool recordingPool,Pin owner={});
    bool rememberEffect(VkDescriptorSet set,VkPipelineLayout layout,u32 slot,
        std::span<const VkWriteDescriptorSet> writes,VkDescriptorPool recordingPool,Pin owner={});
    static bool proves(const vk::GraphicsPipeline &g,const Set &set);
    static bool describeSet(Set &dst,const vk::GameSet &source,std::span<const vk::Recording::Replacement> updates);
};

struct ReplayInput {
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkFrontFace front{};
    VkExtent2D extent{};
    bool flip{};
    bool operator==(const ReplayInput &b) const;
    VkPipelineVertexInputStateCreateInfo view() const &;
    static std::optional<ReplayInput> from(const vk::PipelineSnapshot &snapshot,const vk::GraphicsPipeline &g,
                                          const vk::CommandState &s,const vk::BatchDraw &draw);
};

// One immutable entry per verified native variant and effective input layout.
// The producer retains its VS code and compiles the capture from the same
// selected fragment words. Never look up a capture by the IB hash or stride.
class ReplayPipeline {
    friend struct LiveDevice;
    friend class Replay;
    friend struct ReserveFixture;
    friend class PreparedBatch;
    VkPipeline original{},effective{};
    std::shared_ptr<vk::PipelineLayout> layout;
    std::shared_ptr<vk::PipelineRecipe> source;
    Pin extraLayoutOwner;
    std::shared_ptr<Capture> capture;
    ReplayInput input;
    std::optional<FragmentMode> mode;
    bool rain{},noFade{};
    ReplayPipeline()=default;
    bool matches(const vk::GraphicsPipeline &,const vk::CommandState &,const vk::BatchDraw &) const;
public:
    // Only the pipeline's own retained module pair is eligible.
    static std::shared_ptr<const ReplayPipeline> build(const vk::GraphicsPipeline &g,
        const vk::CommandState &s,const vk::BatchDraw &draw,const Layer &layer,const MaskCode &mask,
        VkDescriptorSetLayout extraLayout,Pin owner,const vk::Loader &api);
};

class Replay {
    friend class PreparedBatch;
    friend struct ReserveFixture;
    struct Stream {u32 slot;vk::Bound data;};
    VkCommandBuffer cmd{};
    VkDescriptorPool pool{};
    size_t pinIndex{};
    std::shared_ptr<const ReplayPipeline> pipeline;
    std::shared_ptr<LayerFrame> frame;
    vk::Bound ib{};
    VkIndexType indexType{};
    std::vector<Stream> streams;
    std::vector<vk::UseSet> sets;
    CaptureDraw draw;
    std::vector<Pin> owners;
    bool current(VkCommandBuffer same,const vk::Recording &recording) const noexcept;
    void bind(const vk::Loader &api) const noexcept;
    bool collect(const vk::GraphicsPipeline &,const vk::CommandState &,const vk::BatchDraw &,const ReplayResources &,
                 vk::Recording &,const ReplayOwners *);
    bool rewrite(vk::Recording &recording,const ReplayOwners &context,std::span<ReplayResources::Set> base);
public:
    // Resetting the recording expires deferred work.
    static std::weak_ptr<const Replay> freeze(vk::Recording &recording,const vk::GraphicsPipeline &g,
        const vk::CommandState &s,const vk::BatchDraw &draw,
        std::shared_ptr<const ReplayPipeline> verified,const ReplayResources &resources,
        std::shared_ptr<LayerFrame> frame,CaptureDraw opacity,const ReplayOwners *context=nullptr);
    VkResult record(VkCommandBuffer sameRecording,const vk::Recording &recording,const vk::Loader &api) const;
};
}
