#pragma once
#include "scripts.h"

namespace ef {
// Parse once before reserving the device queue. Constants and all actual
// script work still run after the private device resources are available.
class ScriptSetup {
    std::filesystem::path root;
    std::unique_ptr<script::Machine> next;
public:
    explicit ScriptSetup(const std::filesystem::path &mods);
    ~ScriptSetup();
    bool needs_graphics() const;
    void activate(Scripts &scripts);
};
} // namespace ef
