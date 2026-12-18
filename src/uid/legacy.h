#pragma once
#include <cstddef>
#include <string_view>
#include <vector>

namespace ef::script { struct File; }

namespace ef::uid {
enum class LegacyStatus { Unrelated, Verified, Conflict };
enum class LegacyField : unsigned { Hud=1, Menu=2, Card=4, MenuName=8 };

// Coordinates refer to the unmodified, parsed File, before compilation.
struct LegacySkip {
    std::size_t section{}, line{};
    LegacyField field{};
};
struct LegacyPlan {
    LegacyStatus status = LegacyStatus::Unrelated;
    std::string_view reason;
    std::vector<LegacySkip> skips;
};

// Only tag the indicated skips. The VM decides whether a specific text
// field is actually under native control for the current draw.
LegacyPlan classify_legacy(const script::File &file);
}
