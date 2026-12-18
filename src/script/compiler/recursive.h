#pragma once
#include "entries.h"
#include <string_view>
#include <functional>
#include <stop_token>

namespace ef::script {
struct File;
class Exclusions {
    struct Pattern;
    std::vector<std::shared_ptr<Pattern>> patterns;
public:
    void add(const std::string &pattern);
    bool matches(std::string_view basename) const;
};

Entries scan_directory(const Entries::Path &directory,bool native,const Exclusions &exclude);
void order_recursive(std::vector<Entries::Path> &paths);

// All recursive roots in one script load share the main INI's exclusions.
// Explicit includes are resolved separately by the compiler.
class RecursiveIncludes {
    using Path=Entries::Path;
    Path root;
    std::vector<Path> visited;
    void scan(Path directory);
public:
    Exclusions exclude;
    Entries entries;
    Path userConfig;
    std::vector<std::string> invalidConditions;
    explicit RecursiveIncludes(const Path &mods);
    Path modsFolder; // Package names are relative to it.
    void add(const Path &base,const std::string &relative);
    void walk(const std::function<void(const File &)> &visit,std::stop_token stop={});
};
} // namespace ef::script
