#pragma once
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstdint>

namespace ef::ttl {
// Remember the pass actually begun by the game. A compatible pipeline
// replica can have different store operations and different final layouts.
struct StoredTargets {
    VkImageLayout colour{},depth{};

    template<class Info> static StoredTargets classic(const Info &info) {
        if (info.subpassCount!=1 || info.pNext || info.flags) return {};
        const auto &sub=info.pSubpasses[0];
        if (!sub.colorAttachmentCount || sub.colorAttachmentCount>2 || !sub.pColorAttachments ||
            !sub.pDepthStencilAttachment || sub.pResolveAttachments || sub.flags || sub.inputAttachmentCount) return {};
        const auto c=sub.pColorAttachments[0].attachment,d=sub.pDepthStencilAttachment->attachment;
        if (c>=info.attachmentCount || d>=info.attachmentCount || c==d) return {};
        auto &colour=info.pAttachments[c],&depth=info.pAttachments[d];
        if (colour.storeOp!=VK_ATTACHMENT_STORE_OP_STORE || depth.storeOp!=VK_ATTACHMENT_STORE_OP_STORE ||
            colour.flags || depth.flags || colour.samples!=VK_SAMPLE_COUNT_1_BIT || depth.samples!=VK_SAMPLE_COUNT_1_BIT) return {};
        if constexpr (requires { sub.viewMask; })
            if (sub.viewMask || sub.pNext || colour.pNext || depth.pNext) return {};
        return {colour.finalLayout,depth.finalLayout};
    }

    static StoredTargets dynamic(const VkRenderingInfo &info) {
        if (info.layerCount!=1 || info.viewMask || info.pNext || info.flags || info.pStencilAttachment ||
            !info.colorAttachmentCount || info.colorAttachmentCount>2 ||
            !info.pColorAttachments || !info.pDepthAttachment) return {};
        const auto &c=info.pColorAttachments[0],&z=*info.pDepthAttachment;
        if (!c.imageView || !z.imageView || c.pNext || z.pNext || c.resolveMode || z.resolveMode ||
            c.storeOp!=VK_ATTACHMENT_STORE_OP_STORE || z.storeOp!=VK_ATTACHMENT_STORE_OP_STORE) return {};
        return {c.imageLayout,z.imageLayout};
    }

    bool available() const {
        const bool c=colour==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ||
            colour==VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL || colour==VK_IMAGE_LAYOUT_GENERAL ||
            colour==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        const bool z=depth==VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL ||
            depth==VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL || depth==VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL ||
            depth==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL || depth==VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL ||
            depth==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || depth==VK_IMAGE_LAYOUT_GENERAL ||
            depth==VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL;
        return c && z;
    }
};

struct PassScope {
    StoredTargets stored;
    VkRect2D area{};
    std::uint64_t serial{};
    bool direct{};
    void begin(StoredTargets targets,VkRect2D bounds) {
        direct=false;
        stored=targets;
        area=bounds;
        ++serial;
    }
    bool covers(std::uint32_t width,std::uint32_t height) const {
        return serial && stored.available() && !area.offset.x && !area.offset.y &&
               area.extent.width==width && area.extent.height==height;
    }
};

inline std::uint64_t layer_headroom(std::uint64_t budget,std::uint64_t used) {
    constexpr std::uint64_t MiB=1024*1024;
    if (!budget || used>=budget) return 0;
    const auto free=budget-used;
    const auto reserve=std::max<std::uint64_t>(512*MiB,budget/10);
    if (free<=reserve) return 0;
    return std::min({free-reserve,budget/8,1024*MiB});
}
}
