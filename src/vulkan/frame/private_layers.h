#pragma once
#include "script/redirect.h"

namespace ef::vk {
bool private_layers(std::span<const TargetCommand> commands,const Output &ordinary,
                    std::vector<OverlayItem> &items);
bool same_layers(std::span<const OverlayItem> a,std::span<const OverlayItem> b);
}
