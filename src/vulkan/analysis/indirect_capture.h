#pragma once
#include "vulkan/resources/buffers.h"

namespace ef::vk {
struct CommandState;
struct Recording;
struct ArgumentCapture;

// The caller holds the registry lock. These observations describe the
// end of the pass only. They are never input to the execution engine.
bool has_indirect_samples() noexcept;
void sample_indirect(VkCommandBuffer cmd,const CommandState &state,Bound arguments,Bound counter,
                     u32 maximum,u32 stride,bool indexed) noexcept;
void finish_indirect(VkCommandBuffer cmd,Recording &record,const CommandState &state) noexcept;
void retire_indirect(Recording &record) noexcept;
}
