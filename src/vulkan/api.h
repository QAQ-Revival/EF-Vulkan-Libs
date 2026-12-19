#pragma once
#include <windows.h>
#include <vulkan/vulkan.h>

// Use the Vulkan entry name consistently, even if Win32 headers came first.
#undef CreateSemaphore

namespace ef::vk {
#define EF_VULKAN_API(X) X(CreateDevice) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetPhysicalDeviceMemoryProperties2) X(EnumerateDeviceExtensionProperties) \
    X(CreateBuffer) X(CreateBufferView) X(DestroyBufferView) X(GetBufferMemoryRequirements) X(AllocateMemory) X(BindBufferMemory) X(MapMemory) \
    X(UnmapMemory) X(FreeMemory) X(DestroyBuffer) X(DestroyDevice) X(BeginCommandBuffer) X(FreeCommandBuffers) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdDrawIndexed) X(CmdDrawIndexedIndirect) X(CmdDrawIndirect) X(QueuePresentKHR) \
    X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdBindPipeline) \
    X(ResetCommandPool) X(ResetCommandBuffer) X(DestroyDescriptorPool) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreateDescriptorPool) X(ResetDescriptorPool) \
    X(AllocateDescriptorSets) X(FreeDescriptorSets) X(UpdateDescriptorSets) X(CmdBindDescriptorSets) \
    X(CreateImage) X(CreateImageView) X(DestroyImage) X(DestroyImageView) X(CmdCopyBufferToImage) X(CmdCopyBuffer) \
    X(CreateSwapchainKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(GetDeviceQueue) X(GetDeviceQueue2) \
    X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) X(CreateSampler) X(DestroySampler) \
    X(CreateCommandPool) X(CmdBeginRenderPass) X(CmdEndRenderPass) X(EndCommandBuffer) X(CmdDraw) X(QueueSubmit) \
    X(CreateSemaphore) X(DestroySemaphore) X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences) \
    X(CmdSetBlendConstants) X(GetPhysicalDeviceFormatProperties) X(GetImageMemoryRequirements) X(BindImageMemory) \
    X(CmdPipelineBarrier) X(CmdFillBuffer) X(CreateComputePipelines) X(CmdDispatch) \
    X(CmdSetViewport) X(CmdSetScissor)
struct Loader {
    PFN_vkGetInstanceProcAddr instance;
    PFN_vkGetDeviceProcAddr device;
#define FIELD(fn) PFN_vk##fn fn;
    EF_VULKAN_API(FIELD)
#undef FIELD
};
extern Loader api;
} // namespace ef::vk
