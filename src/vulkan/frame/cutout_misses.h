#pragma once
#include <array>
#include <cstdint>
#include <iosfwd>

namespace ef {
struct Input;
namespace vk {
struct GraphicsPipeline;
enum class CutoutError { Pipeline,Texture,View,Pool,Upload,Set,MeshUV };

// One short breakdown per existing metrics window. Only failures enter
// this table. Neither per-draw strings nor resource handles are retained.
class CutoutMisses {
    using U=std::uint32_t;
    struct Key {
        U ib,vs,ps,colors,vsIn,vsOut,psIn,stages;
        bool depth,wide,enabled,extended,vertex,fragment,effects;
        CutoutError error;
        bool operator==(const Key &) const=default;
    };
    struct Row {Key key{};const char *reason{};std::uint64_t count{};};
    std::array<Row,8> rows{};
    U used{};
    std::uint64_t other{};
public:
    void note(const Input &input,const GraphicsPipeline &pipeline,bool wide,CutoutError error) noexcept;
    void append(std::ostream &out);
};
}
}
