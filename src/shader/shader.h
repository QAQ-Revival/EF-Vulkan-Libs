#pragma once
#include "efmi/rules.h"
#include <span>
#include <string_view>
#include <vulkan/vulkan.h>

namespace ef {
enum class FragmentMode { Script, Glow, Cutout, MaskedGlow, Rain };
struct Register {
    u32 set, binding;
    VkDescriptorType type;
    u32 size, stride;
    bool uintImage{};
    bool sampled2D{};
    u32 used{};
    bool indexed{};
    u32 packedStride{};
};
struct Interface {
    u32 outputs{};
    bool replayable{},uv0{},color0{};
    int rainSlot=-1,discardSlot=-1;
    bool singleRainSample{};
    std::vector<Register> cb, t;
    std::vector<u32> sampled;
    std::vector<Register> bindings;
    VkShaderStageFlags stage{};
    u32 fingerprint{};
    bool drawIndex{};
};
Interface reflect(std::span<const u32> words);
std::vector<u32> compile_hlsl(std::string_view src, VkShaderStageFlagBits stage, std::string &error);
} // namespace ef
