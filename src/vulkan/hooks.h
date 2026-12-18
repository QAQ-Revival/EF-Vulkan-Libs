#pragma once
#include "efmi/rules.h"
#include <vulkan/vulkan.h>

namespace ef::vk {
// device.cpp
VkResult VKAPI_CALL onCreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *info,
        const VkAllocationCallbacks *allocator, VkDevice *device);
void VKAPI_CALL onDestroyDevice(VkDevice d, const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onCreateSampler(VkDevice d,const VkSamplerCreateInfo *info,const VkAllocationCallbacks *a,VkSampler *out);
void VKAPI_CALL onDestroySampler(VkDevice d,VkSampler sampler,const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onResetCommandBuffer(VkCommandBuffer cmd,VkCommandBufferResetFlags flags);

// resources/buffers.cpp
VkResult VKAPI_CALL onCreateBuffer(VkDevice d, const VkBufferCreateInfo *i, const VkAllocationCallbacks *a, VkBuffer *b);
void VKAPI_CALL onDestroyBuffer(VkDevice d, VkBuffer b, const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onCreateBufferView(VkDevice,const VkBufferViewCreateInfo *,const VkAllocationCallbacks *,VkBufferView *);
void VKAPI_CALL onDestroyBufferView(VkDevice,VkBufferView,const VkAllocationCallbacks *);
VkResult VKAPI_CALL onBindBufferMemory(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize offset);
VkResult onBindBufferMemory2(PFN_vkBindBufferMemory2 next,VkDevice d, u32 count, const VkBindBufferMemoryInfo *infos);
VkResult VKAPI_CALL onMapMemory(VkDevice d, VkDeviceMemory m, VkDeviceSize off, VkDeviceSize size, VkMemoryMapFlags flags, void **out);
VkResult onMapMemory2(PFN_vkMapMemory2 next,VkDevice d, const VkMemoryMapInfo *i, void **out);
void VKAPI_CALL onUnmapMemory(VkDevice d, VkDeviceMemory m);
VkResult onUnmapMemory2(PFN_vkUnmapMemory2 next,VkDevice d, const VkMemoryUnmapInfo *i);
void VKAPI_CALL onFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a);

// resources/index_tracking.cpp
void VKAPI_CALL onCmdCopyBuffer(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,u32 count,const VkBufferCopy *copies);
void onCmdCopyBuffer2(PFN_vkCmdCopyBuffer2 next,VkCommandBuffer cmd,const VkCopyBufferInfo2 *i);
void onCmdUpdateBuffer(PFN_vkCmdUpdateBuffer next,VkCommandBuffer cmd,VkBuffer dst,VkDeviceSize offset,
                       VkDeviceSize size,const void *data);
void onCmdFillBuffer(PFN_vkCmdFillBuffer next,VkCommandBuffer cmd,VkBuffer dst,VkDeviceSize offset,
                     VkDeviceSize size,u32 pattern);
void onCmdCopyImageToBuffer(PFN_vkCmdCopyImageToBuffer next,VkCommandBuffer cmd,VkImage src,VkImageLayout layout,
                            VkBuffer dst,u32 count,const VkBufferImageCopy *regions);
void onCmdCopyImageToBuffer2(PFN_vkCmdCopyImageToBuffer2 next,VkCommandBuffer cmd,const VkCopyImageToBufferInfo2 *info);
void onCmdCopyQueryPoolResults(PFN_vkCmdCopyQueryPoolResults next,VkCommandBuffer cmd,VkQueryPool pool,
                               u32 first,u32 count,VkBuffer dst,VkDeviceSize offset,VkDeviceSize stride,VkQueryResultFlags flags);

// resources/descriptors.cpp
VkResult VKAPI_CALL onCreateDescriptorSetLayout(VkDevice d,const VkDescriptorSetLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkDescriptorSetLayout *out);
void VKAPI_CALL onDestroyDescriptorSetLayout(VkDevice d,VkDescriptorSetLayout layout,const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onAllocateDescriptorSets(VkDevice d,const VkDescriptorSetAllocateInfo *ci,VkDescriptorSet *sets);
VkResult VKAPI_CALL onFreeDescriptorSets(VkDevice d,VkDescriptorPool pool,u32 n,const VkDescriptorSet *sets);
VkResult VKAPI_CALL onResetDescriptorPool(VkDevice d,VkDescriptorPool pool,VkDescriptorPoolResetFlags flags);
void VKAPI_CALL onDestroyDescriptorPool(VkDevice d,VkDescriptorPool pool,const VkAllocationCallbacks *a);
void VKAPI_CALL onUpdateDescriptorSets(VkDevice d,u32 writes,const VkWriteDescriptorSet *w,u32 copies,const VkCopyDescriptorSet *c);
VkResult onCreateDescriptorUpdateTemplate(PFN_vkCreateDescriptorUpdateTemplate next,VkDevice d,const VkDescriptorUpdateTemplateCreateInfo *ci,
        const VkAllocationCallbacks *a,VkDescriptorUpdateTemplate *out);
void onDestroyDescriptorUpdateTemplate(PFN_vkDestroyDescriptorUpdateTemplate next,VkDevice d,VkDescriptorUpdateTemplate t,const VkAllocationCallbacks *a);
void onUpdateDescriptorSetWithTemplate(PFN_vkUpdateDescriptorSetWithTemplate next,VkDevice d,VkDescriptorSet set,VkDescriptorUpdateTemplate t,const void *data);
void VKAPI_CALL onCmdBindDescriptorSets(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipelineLayout layout,
        u32 first,u32 n,const VkDescriptorSet *sets,u32 m,const u32 *offsets);
void onCmdBindDescriptorSets2(PFN_vkCmdBindDescriptorSets2 next,VkCommandBuffer cmd,const VkBindDescriptorSetsInfo *i);

// resources/textures.cpp
VkResult VKAPI_CALL onCreateImage(VkDevice d,const VkImageCreateInfo *info,const VkAllocationCallbacks *a,VkImage *image);
VkResult VKAPI_CALL onCreateImageView(VkDevice d,const VkImageViewCreateInfo *info,const VkAllocationCallbacks *a,VkImageView *view);
void VKAPI_CALL onDestroyImage(VkDevice d,VkImage img,const VkAllocationCallbacks *a);
void VKAPI_CALL onDestroyImageView(VkDevice d,VkImageView v,const VkAllocationCallbacks *a);
void VKAPI_CALL onCmdCopyBufferToImage(VkCommandBuffer cmd,VkBuffer buffer,VkImage image,VkImageLayout layout,
        u32 count,const VkBufferImageCopy *copies);
void onCmdCopyBufferToImage2(PFN_vkCmdCopyBufferToImage2 next,VkCommandBuffer cmd,const VkCopyBufferToImageInfo2 *i);
void onCmdClearColorImage(PFN_vkCmdClearColorImage next,VkCommandBuffer cmd,VkImage image,VkImageLayout layout,
    const VkClearColorValue *value,u32 count,const VkImageSubresourceRange *ranges);
void onCmdCopyImage(PFN_vkCmdCopyImage next,VkCommandBuffer cmd,VkImage src,VkImageLayout from,
    VkImage dst,VkImageLayout to,u32 count,const VkImageCopy *copies);
void onCmdBlitImage(PFN_vkCmdBlitImage next,VkCommandBuffer cmd,VkImage src,VkImageLayout from,
    VkImage dst,VkImageLayout to,u32 count,const VkImageBlit *copies,VkFilter filter);
void onCmdResolveImage(PFN_vkCmdResolveImage next,VkCommandBuffer cmd,VkImage src,VkImageLayout from,
    VkImage dst,VkImageLayout to,u32 count,const VkImageResolve *copies);
void onCmdCopyImage2(PFN_vkCmdCopyImage2 next,VkCommandBuffer cmd,const VkCopyImageInfo2 *i);
void onCmdBlitImage2(PFN_vkCmdBlitImage2 next,VkCommandBuffer cmd,const VkBlitImageInfo2 *i);
void onCmdResolveImage2(PFN_vkCmdResolveImage2 next,VkCommandBuffer cmd,const VkResolveImageInfo2 *i);

// draw/pipelines.cpp
VkResult VKAPI_CALL onCreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo *ci,const VkAllocationCallbacks *a,VkShaderModule *out);
void VKAPI_CALL onDestroyShaderModule(VkDevice d,VkShaderModule m,const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onCreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkPipelineLayout *out);
void VKAPI_CALL onDestroyPipelineLayout(VkDevice d,VkPipelineLayout layout,const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onCreateGraphicsPipelines(VkDevice d, VkPipelineCache cache, u32 count,
        const VkGraphicsPipelineCreateInfo *info, const VkAllocationCallbacks *a, VkPipeline *out);
void VKAPI_CALL onDestroyPipeline(VkDevice d, VkPipeline p, const VkAllocationCallbacks *a);
// The pipeline to bind for a game pipeline: its twin while a switch removes
// a post-processing effect. Caller holds the registry lock.
VkPipeline game_pipeline(VkPipeline p);
VkResult VKAPI_CALL onCreateComputePipelines(VkDevice d,VkPipelineCache cache,u32 count,
        const VkComputePipelineCreateInfo *info,const VkAllocationCallbacks *a,VkPipeline *out);

// draw/render_targets.cpp
VkResult VKAPI_CALL onCreateRenderPass(VkDevice d,const VkRenderPassCreateInfo *i,const VkAllocationCallbacks *a,VkRenderPass *pass);
VkResult onCreateRenderPass2(PFN_vkCreateRenderPass2 next,VkDevice d,const VkRenderPassCreateInfo2 *i,
                              const VkAllocationCallbacks *a,VkRenderPass *pass);
void VKAPI_CALL onDestroyRenderPass(VkDevice d,VkRenderPass pass,const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onCreateFramebuffer(VkDevice d,const VkFramebufferCreateInfo *i,const VkAllocationCallbacks *a,VkFramebuffer *fb);
void VKAPI_CALL onDestroyFramebuffer(VkDevice d,VkFramebuffer fb,const VkAllocationCallbacks *a);
void VKAPI_CALL onCmdBeginRenderPass(VkCommandBuffer cmd,const VkRenderPassBeginInfo *i,VkSubpassContents contents);
void onCmdBeginRenderPass2(PFN_vkCmdBeginRenderPass2 next,VkCommandBuffer cmd,
                           const VkRenderPassBeginInfo *i,const VkSubpassBeginInfo *subpass);
void onCmdBeginRendering(PFN_vkCmdBeginRendering next,VkCommandBuffer cmd,const VkRenderingInfo *i);
void onCmdEndRendering(PFN_vkCmdEndRendering next,VkCommandBuffer cmd);
void onCmdEndRenderPass(PFN_vkCmdEndRenderPass next,VkCommandBuffer cmd);
void onCmdEndRenderPass2(PFN_vkCmdEndRenderPass2 next,VkCommandBuffer cmd,const VkSubpassEndInfo *end);
void onCmdPipelineBarrier(PFN_vkCmdPipelineBarrier next,VkCommandBuffer cmd,VkPipelineStageFlags src,
    VkPipelineStageFlags dst,VkDependencyFlags flags,u32 memoryCount,const VkMemoryBarrier *memory,
    u32 bufferCount,const VkBufferMemoryBarrier *buffers,u32 imageCount,const VkImageMemoryBarrier *images);
void onCmdPipelineBarrier2(PFN_vkCmdPipelineBarrier2 next,VkCommandBuffer cmd,const VkDependencyInfo *info);
void onCmdSetViewport(PFN_vkCmdSetViewport next,VkCommandBuffer cmd,u32 first,u32 count,const VkViewport *values);
void onCmdSetViewportWithCount(PFN_vkCmdSetViewportWithCount next,VkCommandBuffer cmd,u32 count,const VkViewport *values);
void onCmdSetScissor(PFN_vkCmdSetScissor next,VkCommandBuffer cmd,u32 first,u32 count,const VkRect2D *values);
void onCmdSetScissorWithCount(PFN_vkCmdSetScissorWithCount next,VkCommandBuffer cmd,u32 count,const VkRect2D *values);
void onCmdSetDepthTestEnable(PFN_vkCmdSetDepthTestEnable next,VkCommandBuffer cmd,VkBool32 v);
void onCmdSetDepthWriteEnable(PFN_vkCmdSetDepthWriteEnable next,VkCommandBuffer cmd,VkBool32 v);
void onCmdSetDepthCompareOp(PFN_vkCmdSetDepthCompareOp next,VkCommandBuffer cmd,VkCompareOp op);
void onCmdSetStencilTestEnable(PFN_vkCmdSetStencilTestEnable next,VkCommandBuffer cmd,VkBool32 v);

// command_buffers.cpp
VkResult VKAPI_CALL onAllocateCommandBuffers(VkDevice d, const VkCommandBufferAllocateInfo *i, VkCommandBuffer *commands);
void VKAPI_CALL onFreeCommandBuffers(VkDevice d, VkCommandPool pool, u32 count, const VkCommandBuffer *commands);
void VKAPI_CALL onDestroyCommandPool(VkDevice d, VkCommandPool pool, const VkAllocationCallbacks *a);
VkResult VKAPI_CALL onResetCommandPool(VkDevice d,VkCommandPool pool,VkCommandPoolResetFlags flags);
VkResult VKAPI_CALL onBeginCommandBuffer(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *i);
void VKAPI_CALL onCmdBindPipeline(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipeline p);
void VKAPI_CALL onCmdSetBlendConstants(VkCommandBuffer cmd,const float values[4]);
void VKAPI_CALL onCmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkIndexType type);
void onCmdBindIndexBuffer2(PFN_vkCmdBindIndexBuffer2 next,VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkDeviceSize size, VkIndexType type);
void VKAPI_CALL onCmdBindVertexBuffers(VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b, const VkDeviceSize *o);
void onCmdBindVertexBuffers2(PFN_vkCmdBindVertexBuffers2 next,VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b,
        const VkDeviceSize *off, const VkDeviceSize *sizes, const VkDeviceSize *strides);
void onCmdExecuteCommands(PFN_vkCmdExecuteCommands next,VkCommandBuffer cmd,u32 count,const VkCommandBuffer *children);

// draw/indexed_draw.cpp
void onCmdDraw(PFN_vkCmdDraw next,VkCommandBuffer cmd,u32 count,u32 instances,u32 first,u32 start);
// analysis/hunting.cpp
void onCmdDispatch(PFN_vkCmdDispatch next,VkCommandBuffer cmd,u32 x,u32 y,u32 z);
void onCmdDispatchBase(PFN_vkCmdDispatchBase next,VkCommandBuffer cmd,u32 bx,u32 by,u32 bz,u32 x,u32 y,u32 z);
void onCmdDispatchIndirect(PFN_vkCmdDispatchIndirect next,VkCommandBuffer cmd,VkBuffer args,VkDeviceSize offset);
void onCmdDrawIndirect(PFN_vkCmdDrawIndirect next,VkCommandBuffer cmd,VkBuffer args,
                       VkDeviceSize offset,u32 count,u32 stride);
void onCmdDrawIndirectCount(PFN_vkCmdDrawIndirectCount next,VkCommandBuffer cmd,VkBuffer args,
                            VkDeviceSize offset,VkBuffer counter,VkDeviceSize countOffset,u32 maximum,u32 stride);
void VKAPI_CALL onCmdDrawIndexed(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start);
void onCmdDrawIndexedIndirect(PFN_vkCmdDrawIndexedIndirect next,VkCommandBuffer cmd,VkBuffer args,
                              VkDeviceSize offset,u32 count,u32 stride);
void onCmdDrawIndexedIndirectCount(PFN_vkCmdDrawIndexedIndirectCount next,VkCommandBuffer cmd,VkBuffer args,
                                   VkDeviceSize offset,VkBuffer countBuffer,VkDeviceSize countOffset,u32 maximum,u32 stride);

// frame/frame.cpp
void onSetLatencyMarkerNV(PFN_vkSetLatencyMarkerNV next,VkDevice device,VkSwapchainKHR swapchain,const VkSetLatencyMarkerInfoNV *info);

// frame/surface.cpp
void VKAPI_CALL onGetDeviceQueue(VkDevice d,u32 family,u32 index,VkQueue *q);
void VKAPI_CALL onGetDeviceQueue2(VkDevice d,const VkDeviceQueueInfo2 *info,VkQueue *q);
VkResult VKAPI_CALL onCreateSwapchainKHR(VkDevice d,const VkSwapchainCreateInfoKHR *ci,const VkAllocationCallbacks *a,VkSwapchainKHR *out);
VkResult VKAPI_CALL onGetSwapchainImagesKHR(VkDevice device,VkSwapchainKHR chain,u32 *count,VkImage *images);
void VKAPI_CALL onDestroySwapchainKHR(VkDevice d,VkSwapchainKHR chain,const VkAllocationCallbacks *a);

// submission.cpp
VkResult VKAPI_CALL onQueueSubmit(VkQueue q,u32 n,const VkSubmitInfo *submits,VkFence fence);
VkResult onQueueSubmit2(PFN_vkQueueSubmit2 next,VkQueue q,u32 n,const VkSubmitInfo2 *submits,VkFence fence);
VkResult VKAPI_CALL onQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info);
std::string caller_module(const void *address);
} // namespace ef::vk
