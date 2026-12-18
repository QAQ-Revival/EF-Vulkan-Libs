#pragma once
#include "vulkan/api.h"
#include "efmi/rules.h"
#include <array>
#include <span>
#include <vector>

namespace ef::vk {
struct CommandState;
struct GraphicsPipeline;
struct Recording;
struct DrawEvent;
struct LuminanceCapture;

// The game's compute bind point as recorded so far. An injected dispatch
// replays these bindings in their original order afterwards.
struct ComputeTrace {
    struct Set {
        VkPipelineLayout layout{};
        VkDescriptorSet set{};
        std::vector<u32> offsets;
        uint64_t order{};
        bool registered{};
    };
    VkPipeline pipeline{};
    std::array<Set,8> sets;
    uint64_t next{};
    bool unknown{};
    void forget() {const bool lost=unknown;*this={};unknown=lost;}
};

// The caller holds the registry lock. A manual capture can summarise the
// colour images read by small screen passes after each pass ends. Only
// anonymous counts leave the GPU. They never influence a draw.
bool has_luminance_requests() noexcept;
void request_luminance(VkCommandBuffer cmd,const CommandState &state,const GraphicsPipeline &pipeline,
                       const DrawEvent &event,unsigned sequence) noexcept;
void adopt_luminance(VkCommandBuffer cmd,const CommandState &parent,u32 count,const VkCommandBuffer *children) noexcept;
void finish_luminance(VkCommandBuffer cmd,Recording &record,const CommandState &state) noexcept;
void retire_luminance(Recording &record) noexcept;
void release_luminance() noexcept;
void save_fragment(const GraphicsPipeline &pipeline,const DrawEvent &event) noexcept;
void save_program(uint64_t hash,std::span<const u32> code,const char *suffix) noexcept;
void forget_compute(VkCommandBuffer cmd);
}
