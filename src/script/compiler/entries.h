#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ef::script {
// Selected files use the legacy logical name, even for a standalone native
// package. This keeps sort order and implicit script namespaces stable.
struct Entries {
    using Path=std::filesystem::path;
    std::vector<Path> files;
    std::map<std::wstring,Path> replacements;
    std::vector<std::string> warnings;

    Path select(const Path &logical) const;
};
Entries scan_entries(const std::filesystem::path &directory,bool native=true);
} // namespace ef::script
