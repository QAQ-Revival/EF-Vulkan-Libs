#pragma once
#include <filesystem>
#include <string_view>
#include "visibility.h"

namespace ef::uid {
struct Settings {
    unsigned controlled{},hidden{};
    bool valid=true;
    unsigned bits() const {return controlled|(hidden<<targetBits);}
    static Settings decode(unsigned bits) {return {bits&targetMask,(bits>>targetBits)&targetMask};}
    bool manages(Target t) const {return (controlled&unsigned(t))!=0;}
    bool hides(Target t) const {return (hidden&unsigned(t))!=0;}
    bool operator==(const Settings &) const=default;
};
Settings parse_settings(std::string_view text);
Settings parse_names(std::string_view text);
Settings read_settings(const std::filesystem::path &base) noexcept;
Settings read_names(const std::filesystem::path &base) noexcept;
}
