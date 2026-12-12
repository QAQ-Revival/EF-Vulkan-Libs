#include "rules.h"
#include <iostream>

int wmain(int argc, wchar_t **argv) {
    if (argc != 2 || !std::filesystem::is_directory(argv[1])) {
        std::cerr << "Supply the path to an EFMI Mods directory.\n";
        return 2;
    }
    auto p = ef::load(argv[1]);
    size_t hide = 0, mesh = 0;
    for (const auto &[_, rules] : p.by_hash) {
        for (auto &rule : rules) {
            if (rule.replacement) ++mesh;
            else ++hide;
        }
    }
    size_t filters = 0, callbacks = 0;
    for (const auto &[_, tests] : p.pending) for (auto &test : tests) {
        ++filters;
        if (test.callback) ++callbacks;
    }
    std::cout << "Static TextureOverride sections: " << hide << " skips, " << mesh
              << " mesh replacements, " << p.ignored << " unsupported. Distinct hashes: "
              << p.by_hash.size() << ".\nPending selectors: " << filters
              << " including " << callbacks << " EFMI callbacks.\n";
}
