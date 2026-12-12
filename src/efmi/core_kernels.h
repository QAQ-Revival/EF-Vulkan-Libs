#pragma once
#include "resources.h"

namespace ef {
// Static reason for a rejected bone import. Report it only if the fallback fails too.
bool core_dispatch(const std::filesystem::path &source, Compute &cs,InstanceWindow *window=nullptr,
                   std::string_view *reason=nullptr);
} // namespace ef
