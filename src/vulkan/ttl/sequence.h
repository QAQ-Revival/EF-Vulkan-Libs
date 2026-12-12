#pragma once
#include <cstdint>

namespace ef::ttl {
// Metadata only. Serial numbers distinguish handles recycled by the game.
struct Image {
    std::uint64_t serial{};
    std::uint32_t mip{},layer{},width{},height{},format{};
    bool operator==(const Image &) const=default;
    bool extent(const Image &other) const {return width && height && width==other.width && height==other.height;}
};

// One command recording, one subresource pair. The copy must sample the
// depth of this scene, after the lit work, in the same game frame.
struct Sequence {
    Image scene,depth;
    std::uint32_t frame{};
    bool pending(std::uint32_t now) const {return depth.serial && now==frame;}
    bool begin(std::uint32_t now,Image colour,Image z) {
        if (!colour.serial || !z.serial || colour.serial==z.serial || !colour.extent(z) ||
            colour.format!=26 || z.format!=40) return false; // R11G11B10, D32 float
        if (pending(now) && (scene!=colour || depth!=z)) return false;
        scene=colour;depth=z;frame=now;
        return true;
    }
    bool finish(std::uint32_t now,Image source,Image destination) {
        if (!pending(now) || source!=depth || !destination.serial ||
            destination.serial==source.serial || destination.serial==scene.serial ||
            destination.format!=41 || !destination.extent(depth)) return false; // R32 float
        depth={};
        return true;
    }
};
}

namespace ef {
struct Packet;
namespace vk {
struct CommandState;
struct GraphicsPipeline;
void observe_translucent(CommandState &s,const GraphicsPipeline &layout,const Packet &packet);
void observe_depth_copy(CommandState &s);
}
}
