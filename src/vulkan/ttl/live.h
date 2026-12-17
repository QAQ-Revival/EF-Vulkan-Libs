#pragma once
#include "vulkan/api.h"
#include <memory>

namespace ef {
struct Input;
struct Output;
struct Packet;
namespace ttl {
struct Pending;
struct LiveDevice;
struct ReplayResources;
}
namespace vk {
struct CommandState;
struct GraphicsPipeline;
struct BatchDraw;
struct Recording;

// Only the prepared draws from this script invocation may supply data
// for a later replay. Never retain mappings back into the game.
struct ReplayScope {
    Recording *recording{};
    bool completed{};
    ReplayScope(VkCommandBuffer cmd,const CommandState &s,const Input &in,const Output &out) noexcept;
    ~ReplayScope();
    ReplayScope(const ReplayScope &)=delete;
    ReplayScope &operator=(const ReplayScope &)=delete;
};
void queue_layer(VkCommandBuffer cmd,CommandState &s,const GraphicsPipeline &pipeline,const Packet &p,
                 BatchDraw &draw) noexcept;
void mark_copy(VkCommandBuffer cmd,CommandState &s,const VkDescriptorImageInfo &src) noexcept;
void finish_pass(VkCommandBuffer cmd,bool probe=true) noexcept;
void retire_transparency(Recording &record) noexcept;
void forget_capture(VkPipeline pipeline) noexcept;
}
}
