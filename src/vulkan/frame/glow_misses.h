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
        U varying,sampled;
        bool wide,maskOnly,singleRain,material;
        std::string_view cause;
        bool operator==(const Key &) const=default;
    };
    struct Row {Key key{};std::uint64_t count{};};
    std::array<Row,8> rows{};
    U used{};
    struct Auxiliary {U ps{};std::uint64_t count{};};
    std::array<Auxiliary,4> auxiliaryPS{};
    std::uint64_t other{},withoutUV{},alternate{},auxiliary{};
public:
    bool has_auxiliary() const noexcept {return auxiliary!=0;}
    void note_auxiliary(U ps) noexcept;
    void note(const Input &in,const GraphicsPipeline &g,bool wide,bool maskOnly,CutoutError failure) noexcept;
    void append(std::ostream &out);
};
}
