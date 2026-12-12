#pragma once
#include "resources.h"

namespace ef {
enum class SmallKernel {
    None, Face, Height, HeightSelected, HeightRows, HeightRows245, Hide,
    Owner, OwnerOffset, OwnerSelect, SelectedMorph
};
SmallKernel recognize_kernel(std::string_view source);
bool run_small(SmallKernel kernel, Compute &cs);
}
