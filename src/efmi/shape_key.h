#pragma once
#include "resources.h"

namespace ef {
// Add one weighted xyz delta to a packed 16-byte vertex stream. The
// fourth word may contain arbitrary packed attributes. Preserve its bits.
bool apply_shape_key(const View &output,const View &base,const View &shape,float weight,
                     size_t vertices=SIZE_MAX,const View *indices=nullptr);
}
