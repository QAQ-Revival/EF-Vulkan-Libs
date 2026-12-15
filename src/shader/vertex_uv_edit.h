#pragma once
#include "shader.h"
#include <optional>
#include <unordered_map>

namespace ef::shader {
// Add a single output from an existing vertex input. Preserve all other locations.
std::vector<u32> expose_uv(std::span<const u32> words,u32 input,u32 output);
using PortMap=std::unordered_map<u32,u32>;
std::vector<u32> forward_uv(std::span<const u32> words,const PortMap &inputs,const PortMap &outputs,
                            u32 input,u32 output,std::optional<u32> oldOutput);
}
