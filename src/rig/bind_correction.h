#pragma once
#include "skeleton.h"

namespace ef::rig {
bool prepare_corrections(Component &part);
void correct_bind(const Component &part,u32 lod,std::span<unsigned char> palette,
                  u32 firstRow,u32 poseRows,u32 poses);
}
