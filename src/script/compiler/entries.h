#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <istream>
#include <string>
#include <vector>

namespace ef::script {
using JoinedEntries=std::map<std::filesystem::path,std::string>;
std::unique_ptr<std::istream> entry_stream(const std::filesystem::path &path,const JoinedEntries &joined);
// Selected files use the legacy logical name, even for a standalone native
// package. This keeps sort order and implicit script namespaces stable.
struct Entries {
    using Path=std::filesystem::path;
    std::vector<Path> files;
    std::map<std::wstring,Path> replacements;
    std::vector<std::string> warnings;
    JoinedEntries joined;

    Path select(const Path &logical) const;
};
Entries scan_entries(const std::filesystem::path &directory,bool native=true);
} // namespace ef::script
