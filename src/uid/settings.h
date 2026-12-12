#pragma once
#include <filesystem>
#include <string_view>
#include "visibility.h"

namespace ef::uid {
struct Settings {
    unsigned controlled{},hidden{};
    bool valid=true;
    bool manages(Target t) const {return (controlled&unsigned(t))!=0;}
    bool hides(Target t) const {return (hidden&unsigned(t))!=0;}
    bool operator==(const Settings &) const=default;
};
Settings parse_settings(std::string_view text);
Settings read_settings(const std::filesystem::path &base) noexcept;
}
