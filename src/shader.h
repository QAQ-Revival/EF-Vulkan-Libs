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
    u32 packedStride{};
};
struct Interface {
    u32 outputs{};
    bool replayable{};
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
    u32 timestampBits{};
    float timestampPeriod{};
    bool reserve(VkPhysicalDevice gpu, VkDeviceCreateInfo &create, PFN_vkGetPhysicalDeviceQueueFamilyProperties properties);
};
// CPU wall time, including the wait for the private queue. Image staging
// uses that same queue but can also happen outside a compute dispatch.
struct ComputeStats {
    uint64_t small{},dispatches{},images{},repacked{},submitNs{},waitNs{},imageWaitNs{},readbackNs{},readbackBytes{};
    uint64_t staticUploads{},staticHits{},staticBytesSaved{};
    uint64_t sparseUploads{},sparseHits{},sparseBytesSaved{};
    uint64_t inputBytes{},trimmedBytes{},replays{},comparisons{};
    uint64_t samples{},sampledWaitNs{};
    uint64_t compiled{},shared{},compileNs{},pipelineNs{},decodeNs{},decoded{};
    uint64_t precompiled{},backgroundNs{},firstUseNs{};
    double sampledGpuNs{};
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
    void prewarm(std::vector<std::filesystem::path> files);
    void finish_prewarm();
    ComputeStats take_stats();
    bool execute(const std::filesystem::path &file, Compute &cs);
    std::shared_ptr<Texture> image(const View &source);
};
}
