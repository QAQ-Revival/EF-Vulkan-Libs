#pragma once
#include "resources.h"

namespace ef {
enum class HeadLayout { Packed16, Packed40, HighSlots16, HighSlots40 };
bool transform_head(HeadLayout layout,Compute &cs);
}
