#pragma once
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ef::vk {
// One snapshot for all variants of an eligible game pipeline. The info
// pointers refer to this object's storage. Handles are supplied separately.
class PipelineSnapshot {
    struct Stage {
        std::string entry;
        VkSpecializationInfo constants{};
        std::vector<VkSpecializationMapEntry> map;
        std::vector<uint8_t> bytes;
    };
    std::array<Stage,2> data;
    std::array<VkPipelineShaderStageCreateInfo,2> stages;
    VkPipelineVertexInputStateCreateInfo vertex{};
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    VkPipelineViewportStateCreateInfo viewport{};
    std::vector<VkViewport> viewports;
    std::vector<VkRect2D> scissors;
    VkPipelineRasterizationStateCreateInfo raster{};
    VkPipelineMultisampleStateCreateInfo samples{};
    std::array<VkSampleMask,2> mask{};
    VkPipelineDepthStencilStateCreateInfo depth{};
    VkPipelineColorBlendStateCreateInfo blend{};
    std::vector<VkPipelineColorBlendAttachmentState> attachments;
    VkPipelineDynamicStateCreateInfo dynamic{};
    std::vector<VkDynamicState> states;
    VkPipelineRenderingCreateInfo rendering{};
    std::vector<VkFormat> formats;
    bool uses(VkDynamicState state) const;
public:
    PipelineSnapshot()=default;
    PipelineSnapshot(const PipelineSnapshot &)=delete;
    PipelineSnapshot &operator=(const PipelineSnapshot &)=delete;
    VkGraphicsPipelineCreateInfo info{};
    bool capture(const VkGraphicsPipelineCreateInfo &src,VkRenderPass pass,bool colors,bool z);
};
} // namespace ef::vk
