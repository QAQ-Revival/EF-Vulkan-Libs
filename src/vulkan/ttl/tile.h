#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <vulkan/vulkan.h>

namespace ef::ttl {
enum class ScreenUse { Independent, FragCoord, OtherBuiltin, Unsupported, Invalid };
ScreenUse checkLit(std::span<const std::uint32_t> module);

// A conservative screen-space bound for the whole batch, supplied by the caller.
// The archive covers complete 2x2 quads. The live surface keeps absolute
// coordinates, extending from zero through the end of that archive.
class Tile {
    VkExtent2D full;
    VkRect2D area,allocation;
    bool inverted;
    Tile(VkExtent2D f,VkRect2D r,VkRect2D a,bool flip):full(f),area(r),allocation(a),inverted(flip) {}
public:
    static std::optional<Tile> plan(VkExtent2D screen,VkRect2D trusted,VkViewport original,
                                    const VkPhysicalDeviceLimits &limits);
    VkExtent2D screen() const {return full;}
    VkRect2D bounds() const {return area;}
    VkRect2D storage() const {return allocation;}
    VkExtent2D workspace() const {
        return {std::uint32_t(allocation.offset.x)+allocation.extent.width,
                std::uint32_t(allocation.offset.y)+allocation.extent.height};
    }
    bool offset() const {return allocation.offset.x || allocation.offset.y;}
    bool flipped() const {return inverted;}
    VkViewport viewport() const;
    bool operator==(const Tile &other) const;
};
}
