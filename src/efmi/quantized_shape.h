#pragma once
#include "resources.h"

namespace ef {
struct ShapeWeight {
    u32 index;
    float value;
    bool operator==(const ShapeWeight &) const =default;
};

// EFMI stores 127 keys per batch. Each key addresses an interval in the
// shared vertex ID and offset streams. Only position XYZ may change.
View quantized_shape(const View &base,const View &config,const View &ids,const View &offsets,
                     std::span<const ShapeWeight> weights);
} // namespace ef
