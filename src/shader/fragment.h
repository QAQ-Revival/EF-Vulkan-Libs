#pragma once
#include "patch.h"
#include <functional>

namespace ef {
enum class FragmentMode { Script, Glow };
Patched rewrite_fragment(std::span<const u32> words,u32 set,FragmentMode mode,
    const std::function<Patched(std::string &)> &rewrite,std::string &error);
}
