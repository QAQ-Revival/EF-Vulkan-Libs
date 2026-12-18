#pragma once
#include <span>
#include <string_view>

namespace ef::uid {
enum class Target : unsigned { Other=0, Watermark=1, Menu=2, Card=4, MenuName=8, CardName=16 };
constexpr unsigned targetBits=5, targetMask=(1u<<targetBits)-1;
constexpr unsigned uidMask=unsigned(Target::Watermark)|unsigned(Target::Menu)|unsigned(Target::Card);
constexpr unsigned nameMask=unsigned(Target::MenuName)|unsigned(Target::CardName);
static_assert((uidMask|nameMask)==targetMask);

bool name_candidate(std::u16string_view name) noexcept;

// Unity object names only, starting at the text component's own node.
Target identify(std::span<const std::u16string_view> leafToRoot) noexcept;

struct Display {
    int limit{};
    bool culled{};
};

// One instance per live component. Discard it when the component expires.
class Visibility {
    int restoreLimit{};
    bool restoreCull{};
public:
    Display update(Display current,bool hide) noexcept;
    bool owned() const noexcept;
    bool restores_visible() const noexcept {return restoreLimit>0 && restoreCull;}
};
}
