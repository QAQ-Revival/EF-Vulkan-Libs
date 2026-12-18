#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <istream>
#include <string>
#include <vector>

namespace ef::script {
using JoinedEntries=std::map<std::filesystem::path,std::string>;
using ProportionSections=std::map<std::string,std::set<std::string>>;
using ProportionFiles=std::map<std::wstring,ProportionSections>;
std::unique_ptr<std::istream> entry_stream(const std::filesystem::path &path,const JoinedEntries &joined);
// Selected files use the legacy logical name, even for a standalone native
// package. This keeps sort order and implicit script namespaces stable.
struct Entries {
    using Path=std::filesystem::path;
    std::vector<Path> files;
    std::map<std::wstring,Path> replacements;
    // The closest manifest decides the draw type for shared INI helpers.
    // Keep failed children so they cannot inherit a native parent's mode.
    std::map<std::wstring,bool,std::less<>> packages;
    std::vector<std::string> warnings;
    JoinedEntries joined;
    ProportionFiles proportionFiles;

    Path select(const Path &logical) const;
    bool native_package(std::wstring_view foldedPath) const;
    // Folded folder of the nearest manifest, or empty.
    std::wstring package_of(std::wstring_view foldedPath) const;
};
Entries scan_entries(const std::filesystem::path &directory,bool native=true);
} // namespace ef::script
