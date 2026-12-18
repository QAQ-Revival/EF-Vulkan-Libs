#include "colour_output.h"

namespace ef::vk {
ColourOutput ColourOutput::inspect(const VkGraphicsPipelineCreateInfo &info,std::uint32_t bound) {
    ColourOutput state;
    if (!info.pRasterizationState || !info.pColorBlendState ||
        (info.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR)) return state;
    if (!info.renderPass) {
        // With dynamic rendering the attachment formats live on the pipeline.
        auto chain=static_cast<const VkBaseInStructure *>(info.pNext);
        for (;chain;chain=chain->pNext) {
            if (chain->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) continue;
            const auto &render=*reinterpret_cast<const VkPipelineRenderingCreateInfo *>(chain);
            if (!render.pColorAttachmentFormats || render.colorAttachmentCount>state.slots.size()) return {};
            for (std::uint32_t i=0;i<render.colorAttachmentCount;++i)
                if (render.pColorAttachmentFormats[i]!=VK_FORMAT_UNDEFINED) bound|=1u<<i;
            break;
        }
    }
    if (!bound) return state;
    if (auto dyn=info.pDynamicState) {
        for (std::uint32_t i=0;i<dyn->dynamicStateCount;++i) {
            switch (dyn->pDynamicStates[i]) {
            case VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT:
            case VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT:
            case VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT:
            case VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT:
            case VK_DYNAMIC_STATE_COLOR_BLEND_ADVANCED_EXT:
            case VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT:
            case VK_DYNAMIC_STATE_LOGIC_OP_EXT:
            case VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE:return {};
            default:break;
            }
        }
    }
    if (info.pRasterizationState->rasterizerDiscardEnable) return {};
    const auto &colour=*info.pColorBlendState;
    if (colour.pNext || !colour.pAttachments || colour.attachmentCount>state.slots.size()) return {};
    constexpr auto rgb=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    for (std::uint32_t i=0;i<colour.attachmentCount;++i) {
        if (!(bound&(1u<<i))) continue;
        const auto &attachment=colour.pAttachments[i];
        state.blends[i]=attachment;
        const auto mask=attachment.colorWriteMask&rgb;
        state.slots[i]=!mask?Mode::Disabled:mask!=rgb?Mode::Partial:
            colour.logicOpEnable?Mode::Logic:attachment.blendEnable?Mode::Blend:Mode::Direct;
    }
    return state;
}

const char *ColourOutput::name(std::uint32_t index) const noexcept {
    static constexpr const char *names[]={"unknown","direct","blend","partial","disabled","logic"};
    return index<slots.size()?names[unsigned(slots[index])]:names[0];
}
} // namespace ef::vk
