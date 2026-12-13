#include "sampler_cache.h"
#include <cmath>
#include <functional>
#include <tuple>

namespace ef::ttl {
namespace {
bool supported(const VkSamplerCreateInfo &c) {
    auto filter=[](VkFilter f){return f==VK_FILTER_NEAREST || f==VK_FILTER_LINEAR;};
    auto address=[](VkSamplerAddressMode m){return m>=VK_SAMPLER_ADDRESS_MODE_REPEAT && m<=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;};
    return c.sType==VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO && !c.flags && !c.pNext &&
        filter(c.magFilter) && filter(c.minFilter) &&
        (c.mipmapMode==VK_SAMPLER_MIPMAP_MODE_NEAREST || c.mipmapMode==VK_SAMPLER_MIPMAP_MODE_LINEAR) &&
        address(c.addressModeU) && address(c.addressModeV) && address(c.addressModeW) &&
        std::isfinite(c.mipLodBias) && std::isfinite(c.minLod) && std::isfinite(c.maxLod) &&
        c.minLod<=c.maxLod && (!c.anisotropyEnable || (std::isfinite(c.maxAnisotropy) && c.maxAnisotropy>=1)) &&
        (!c.compareEnable || (c.compareOp>=VK_COMPARE_OP_NEVER && c.compareOp<=VK_COMPARE_OP_ALWAYS)) &&
        c.borderColor>=VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK && c.borderColor<=VK_BORDER_COLOR_INT_OPAQUE_WHITE;
}
auto fields(const VkSamplerCreateInfo &c) {
    return std::tie(c.magFilter,c.minFilter,c.mipmapMode,c.addressModeU,c.addressModeV,c.addressModeW,
        c.mipLodBias,c.anisotropyEnable,c.maxAnisotropy,c.compareEnable,c.compareOp,
        c.minLod,c.maxLod,c.borderColor,c.unnormalizedCoordinates);
}
}

void PrivateSampler::release() noexcept {
    if (handle) destroy(device,handle,nullptr);
    handle=VK_NULL_HANDLE;
}

void SamplerCache::start(VkDevice d,PFN_vkCreateSampler make,PFN_vkDestroySampler drop,std::uint32_t maximum) {
    close();
    device=d;create=make;destroy=drop;limit=maximum;
}

std::size_t SamplerCache::find(VkSampler key) const noexcept {
    auto h=std::hash<VkSampler>{}(key);
    h^=h>>12;
    auto vacant=recipes.size();
    for (size_t n=0;n<recipes.size();++n) {
        auto index=(h+n)%recipes.size();
        const auto &slot=recipes[index];
        if (slot.game==key) return index;
        if (!slot.game && vacant==recipes.size()) vacant=index;
        if (!slot.references) break;
    }
    return vacant;
}

void SamplerCache::created(VkSampler key,const VkSamplerCreateInfo &info) noexcept {
    if (!device || !key) return;
    ++observed;
    const auto i=find(key);
    // Keep existing tags usable at capacity. Avoid adopting an untracked
    // alias until all creates we could not store have been balanced.
    if (i==recipes.size() || (untracked && !recipes[i].game)) {++untracked;return;}
    auto slot=&recipes[i];
    if (slot->game) {
        ++slot->references;
        if (!supported(info) || fields(info)!=fields(slot->info)) slot->serial=0;
        return;
    }
    *slot={};slot->game=key;slot->references=1;
    if (!supported(info)) return;
    slot->info=info; // pNext is known null.
    slot->serial=++generation;
}

void SamplerCache::removed(VkSampler key) noexcept {
    if (!key) return;
    auto i=find(key);
    if (i==recipes.size() || recipes[i].game!=key) {
        if (untracked) {--untracked;--observed;}
        return;
    }
    auto slot=&recipes[i];
    --observed;
    if (--slot->references) return;
    for (auto &entry:cache) if (entry.serial==slot->serial) entry.hot.reset();
    *slot={};
    slot->references=1; // Tombstone for other handles in the same probe chain.
}

SamplerCache::Serial SamplerCache::stamp(VkSampler key) const noexcept {
    if (!device || !key) return 0;
    auto i=find(key);
    return i<recipes.size() && recipes[i].game==key?recipes[i].serial:0;
}

std::shared_ptr<PrivateSampler> SamplerCache::acquire(VkDevice d,VkSampler key,Serial serial) {
    if (!d || d!=device || !create || !destroy || !serial || stamp(key)!=serial) return {};
    Entry *vacant=nullptr,*idle=nullptr;
    std::uint32_t active=0;
    for (auto &entry:cache) {
        if (entry.serial==serial) {
            if (auto copy=entry.live.lock()) return copy;
        }
        if (entry.live.expired()) vacant=&entry;
        else {
            ++active;
            if (entry.hot.use_count()==1) idle=&entry;
        }
    }
    if (!vacant && idle) {idle->hot.reset();vacant=idle;--active;}
    if (!vacant || observed>=limit || active>=limit-observed) return {};
    auto copy=std::make_shared<PrivateSampler>();
    VkSampler handle{};
    if (create(d,&recipes[find(key)].info,nullptr,&handle)!=VK_SUCCESS || !handle) return {};
    copy->device=d;copy->destroy=destroy;copy->handle=handle;
    *vacant={serial,copy,copy};
    return copy;
}

void SamplerCache::reload() noexcept {
    for (auto &entry:cache) entry.hot.reset();
}

void SamplerCache::close() noexcept {
    // Also disarm any late external reference before the device goes away.
    for (auto &entry:cache) {
        if (auto copy=entry.live.lock()) copy->release();
        entry={};
    }
    for (auto &slot:recipes) slot={};
    device={};create=nullptr;destroy=nullptr;observed=0;limit=0;untracked=0;
}
}
