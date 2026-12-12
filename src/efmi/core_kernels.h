#pragma once
#include "resources.h"

namespace ef {
bool core_dispatch(const std::filesystem::path &source, Compute &cs,InstanceWindow *window=nullptr);
} // namespace ef
