#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>

namespace ef::vk {
// Process usage and the driver's current budget on the largest local heap.
// This query neither enables device extensions nor changes the game's limits.
struct MemoryBudget {
    VkPhysicalDevice gpu{};
    uint32_t local{};
    uint64_t capacity{},usage{},limit{},peak{},next{};
    void start(VkPhysicalDevice,const VkPhysicalDeviceMemoryProperties &,uint32_t version);
    bool due(uint64_t ms);
    void sample();
};
} // namespace ef::vk
