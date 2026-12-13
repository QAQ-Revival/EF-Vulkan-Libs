#pragma once
#include <cstdint>
#include <filesystem>

namespace ef {
// A substitution may preserve both length and last-write time. Only
// immutable file uploads with a stable identity can cross a reload.
struct FileVersion {
    uint64_t volume{},index{},size{},created{},written{},changed{},usn{};
    bool operator==(const FileVersion &) const = default;
    explicit operator bool() const {return index && usn;}
};
FileVersion file_version(const std::filesystem::path &file);
}
