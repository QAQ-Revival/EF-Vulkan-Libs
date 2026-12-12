#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <filesystem>
#include <map>
#include <vector>

namespace ef::vk {
struct SurfaceSlot {
    VkImage image{};
    VkImageView view{};
    VkFramebuffer framebuffer{};
    VkCommandPool pool{};
    VkCommandBuffer command{};
    VkSemaphore ready{};
    VkFence complete{};
    VkDescriptorPool descriptorPool{};
    std::vector<VkDescriptorSet> sets;
    uint32_t recordedFrame{};
    bool submitted{};
};
struct Surface {
    VkFormat format{};
    VkExtent2D extent{};
    VkRenderPass pass{};
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout layout{};
    VkSampler sampler{};
    std::vector<SurfaceSlot> slots;
    std::map<std::pair<std::filesystem::path,std::filesystem::path>,VkPipeline> pipelines;
    uint32_t family=UINT32_MAX;
    bool failed{};
};

bool make_surface(VkSwapchainKHR chain,Surface &surface,uint32_t family);
void close_surface(Surface &surface);
VkSemaphore paint(VkQueue queue,const VkPresentInfoKHR &present);
} // namespace ef::vk
