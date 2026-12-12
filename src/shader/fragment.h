#pragma once
#include "patch.h"
#include <functional>

namespace ef {
bool add_cutout(std::string &text);
bool add_emission(std::string &text);
Patched rewrite_fragment(std::span<const u32> words,u32 set,FragmentMode mode,
    const std::function<Patched(std::string &)> &rewrite,std::string &error,bool rain=false);
}
