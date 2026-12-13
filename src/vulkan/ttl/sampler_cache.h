#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vulkan/vulkan.h>

namespace ef::ttl {
// Always represents our own successful vkCreateSampler, even if the driver
// interns identical samplers and returns the same numerical handle.
class PrivateSampler {
    friend class SamplerCache;
    VkDevice device{};
    PFN_vkDestroySampler destroy{};
    VkSampler handle{};
    void release() noexcept;
public:
    PrivateSampler()=default;
    PrivateSampler(const PrivateSampler &)=delete;
    ~PrivateSampler() {release();}
    VkSampler get() const {return handle;}
};

// All table operations use the existing device lock. No per-sampler heap
// allocation until a fully checked draw is being frozen for replay.
class SamplerCache {
    using Serial=std::uint64_t;
    struct Recipe {
        VkSampler game{};
        VkSamplerCreateInfo info{};
        Serial serial{};
        std::uint32_t references{};
    };
    struct Entry {
        Serial serial{};
        std::weak_ptr<PrivateSampler> live;
        std::shared_ptr<PrivateSampler> hot;
    };
    std::array<Recipe,2048> recipes{};
    std::array<Entry,64> cache{};
    VkDevice device{};
    PFN_vkCreateSampler create{};
    PFN_vkDestroySampler destroy{};
    Serial generation{};
    std::uint32_t limit{},observed{},untracked{};
    std::size_t find(VkSampler sampler) const noexcept;
public:
    SamplerCache()=default;
    SamplerCache(const SamplerCache &)=delete;
    void start(VkDevice d,PFN_vkCreateSampler make,PFN_vkDestroySampler drop,std::uint32_t maximum);
    void created(VkSampler sampler,const VkSamplerCreateInfo &info) noexcept;
    void removed(VkSampler sampler) noexcept;
    Serial stamp(VkSampler sampler) const noexcept;
    std::shared_ptr<PrivateSampler> acquire(VkDevice d,VkSampler sampler,Serial serial);
    void reload() noexcept;
    void close() noexcept;
};
}
