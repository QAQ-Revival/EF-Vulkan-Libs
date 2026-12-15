#pragma once
#include "vulkan/frame/cutout_misses.h"
#include <array>
#include <cstdint>
#include <iosfwd>
#include <string_view>

namespace ef::vk {
// Record the last attempt for every affected packet. The normal frame
// sampler only describes the first packet in a batch.
class GlowMisses {
    using U=std::uint32_t;
    struct Key {
        U ib,vs,ps,attachments,outputs,uv,color;
        bool wide,maskOnly,singleRain,material;
        std::string_view cause;
        bool operator==(const Key &) const=default;
    };
    struct Row {Key key{};std::uint64_t count{};};
    std::array<Row,8> rows{};
    U used{};
    std::uint64_t other{};
public:
    void note(const Input &in,const GraphicsPipeline &g,bool wide,bool maskOnly,CutoutError failure) noexcept;
    void append(std::ostream &out);
};
}
