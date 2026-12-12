#pragma once
#include "script.h"
#include <vulkan/vulkan.h>

namespace ef {
struct Register {
    u32 set, binding;
    VkDescriptorType type;
    u32 size, stride;
    bool uintImage{};
    bool sampled2D{};
    u32 used{};
    bool indexed{};
};
struct Interface {
    u32 outputs{};
    std::vector<Register> cb, t;
    std::vector<u32> sampled;
    std::vector<Register> bindings;
};
Interface reflect(std::span<const u32> words);
std::vector<u32> compile_hlsl(std::string_view src, VkShaderStageFlagBits stage, std::string &error);

struct ComputeQueue {
    u32 family=UINT32_MAX, index=0;
    std::vector<VkDeviceQueueCreateInfo> infos;
    std::vector<float> priorities;
    std::vector<u32> families;
    bool reserve(VkPhysicalDevice gpu, VkDeviceCreateInfo &create, PFN_vkGetPhysicalDeviceQueueFamilyProperties properties);
};
class Kernels {
    struct Impl;
    std::unique_ptr<Impl> context;
public:
    Kernels();
    ~Kernels();
    void start(VkDevice device,const VkPhysicalDeviceMemoryProperties &memory, const ComputeQueue &queue,
        PFN_vkGetDeviceProcAddr get, std::ostream &log);
    void stop();
    void reload();
    bool execute(const std::filesystem::path &file, Compute &cs);
    std::shared_ptr<Texture> image(const View &source);
};
}
