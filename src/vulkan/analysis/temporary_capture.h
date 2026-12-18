#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace ef::vk {
// A single-use request must still be the same ordinary file and content
// when the frame has been written. Never remove a replacement or a link.
class TemporaryCapture {
    std::filesystem::path file;
    std::string bytes;
    std::uint64_t id{};
    std::uint32_t volume{};
public:
    bool arm(const std::filesystem::path &path,std::string_view original);
    bool consume() const noexcept;
};
}
