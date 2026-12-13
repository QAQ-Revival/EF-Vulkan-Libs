#pragma once
#include "compiler.h"

namespace ef::script {
// Normalize only actual render-target operands. A variable, file or stage
// resource whose name contains one of these words is not a modifier.
inline TargetBinding target_operand(string &value) {
    TargetBinding binding;
    binding.route=TargetRoute::Unsupported;
    bool ref=false;
    for (;;) {
        if (!ref && (take(value,"ref ") || take(value,"reference "))) ref=true;
        else if (!binding.viewport && take(value,"set_viewport ")) binding.viewport=true;
        else if (!binding.uncached && take(value,"no_view_cache ")) binding.uncached=true;
        else break;
    }
    if (value=="bb") binding.route=TargetRoute::BackBuffer;
    else if (value.starts_with("resource") && value.size()>8 &&
             value.find_first_of(" \t[]()>")==string::npos) binding.route=TargetRoute::Resource;
    return binding;
}
}
