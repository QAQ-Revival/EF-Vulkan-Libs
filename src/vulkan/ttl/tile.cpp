#include "tile.h"
#include <algorithm>

namespace ef::ttl {
std::optional<Tile> Tile::plan(VkExtent2D screen,VkRect2D trusted,VkViewport vp,
                               const VkPhysicalDeviceLimits &limits) {
    const auto [w,h]=screen;
    if (!w || !h || w>(1u<<23) || h>(1u<<23) ||
        w>limits.maxViewportDimensions[0] || h>limits.maxViewportDimensions[1] ||
        w>limits.maxFramebufferWidth || h>limits.maxFramebufferHeight) return {};
    const bool flip=vp.height<0;
    if (vp.x!=0 || vp.y!=(flip?float(h):0.f) || vp.width!=float(w) ||
        vp.height!=(flip?-float(h):float(h)) || vp.minDepth!=0 || vp.maxDepth!=1) return {};
    const auto [x,y]=trusted.offset;
    const auto [width,height]=trusted.extent;
    if (x<0 || y<0 || !width || !height || width>w || height>h ||
        std::uint32_t(x)>w-width || std::uint32_t(y)>h-height) return {};
    const auto left=std::uint32_t(x)&~1u,top=std::uint32_t(y)&~1u;
    const auto right=std::min(w,(std::uint32_t(x)+width+1u)&~1u);
    const auto bottom=std::min(h,(std::uint32_t(y)+height+1u)&~1u);
    const VkRect2D storage{{int(left),int(top)},{right-left,bottom-top}};
    if (right>limits.maxImageDimension2D || bottom>limits.maxImageDimension2D ||
        limits.viewportBoundsRange[0]>0 || float(std::max(w,h))>limits.viewportBoundsRange[1]) return {};
    return Tile(screen,trusted,storage,flip);
}

VkViewport Tile::viewport() const {
    const auto h=float(full.height);
    // Even an integer translation can change interpolation rounding. Leave the
    // rasterizer's viewport identical, including its signed height.
    return {0,inverted?h:0.f,float(full.width),inverted?-h:h,0,1};
}

bool Tile::operator==(const Tile &other) const {
    return full.width==other.full.width && full.height==other.full.height && inverted==other.inverted &&
        area.offset.x==other.area.offset.x && area.offset.y==other.area.offset.y &&
        area.extent.width==other.area.extent.width && area.extent.height==other.area.extent.height;
}
}
