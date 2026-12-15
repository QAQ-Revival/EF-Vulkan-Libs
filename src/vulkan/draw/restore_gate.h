#pragma once
#include "restore_trace.h"
#include <atomic>
#include <cstring>

namespace ef::vk {
inline VkResult onEndCommandBuffer(PFN_vkEndCommandBuffer next,VkCommandBuffer cmd) {
    invalidateRestore(cmd);
    return next(cmd);
}

// Untracked state may have been set for a later pipeline. Forward the call
// unchanged through its exact core/extension entry, but lose the restore proof.
template<class Fn,bool deviceLookup,int tag> struct Untracked;
template<bool deviceLookup,int tag,class... Args>
struct Untracked<void (VKAPI_PTR *)(VkCommandBuffer,Args...),deviceLookup,tag> {
    using Fn=void (VKAPI_PTR *)(VkCommandBuffer,Args...);
    static inline std::atomic<Fn> next{};
    static void VKAPI_CALL call(VkCommandBuffer cmd,Args... args) {
        invalidateRestore(cmd);
        next.load()(cmd,args...);
    }
    static PFN_vkVoidFunction bind(PFN_vkVoidFunction real) {
        next.store(reinterpret_cast<Fn>(real));
        return reinterpret_cast<PFN_vkVoidFunction>(call);
    }
};

template<bool deviceLookup>
PFN_vkVoidFunction guardRestore(const char *name,PFN_vkVoidFunction real) {
    if (!real || std::strncmp(name,"vkCmd",5)!=0) return real;
#define UNKNOWN(fn) if (!std::strcmp(name,"vk" #fn)) return Untracked<PFN_vk##fn,deviceLookup,__LINE__>::bind(real);
    UNKNOWN(CmdBeginConditionalRenderingEXT)
    UNKNOWN(CmdBeginConditionalRendering2EXT)
    UNKNOWN(CmdBeginQuery)
    UNKNOWN(CmdBeginQueryIndexedEXT)
    UNKNOWN(CmdBeginTransformFeedbackEXT)
    UNKNOWN(CmdBeginTransformFeedback2EXT)
    UNKNOWN(CmdBindDescriptorBufferEmbeddedSamplers2EXT)
    UNKNOWN(CmdBindDescriptorBufferEmbeddedSamplersEXT)
    UNKNOWN(CmdBindDescriptorBuffersEXT)
    UNKNOWN(CmdBindIndexBuffer3KHR)
    UNKNOWN(CmdBindInvocationMaskHUAWEI)
    UNKNOWN(CmdBindPipelineShaderGroupNV)
    UNKNOWN(CmdBindResourceHeapEXT)
    UNKNOWN(CmdBindSamplerHeapEXT)
    UNKNOWN(CmdBindShadersEXT)
    UNKNOWN(CmdBindShadingRateImageNV)
    UNKNOWN(CmdBindTileMemoryQCOM)
    UNKNOWN(CmdBindTransformFeedbackBuffersEXT)
    UNKNOWN(CmdBindTransformFeedbackBuffers2EXT)
    UNKNOWN(CmdBindVertexBuffers3KHR)
    UNKNOWN(CmdExecuteGeneratedCommandsEXT)
    UNKNOWN(CmdExecuteGeneratedCommandsNV)
    UNKNOWN(CmdPushConstants)
    UNKNOWN(CmdWaitEvents)
    UNKNOWN(CmdWaitEvents2)
    UNKNOWN(CmdWaitEvents2KHR)
    UNKNOWN(CmdPushConstants2)
    UNKNOWN(CmdPushConstants2KHR)
    UNKNOWN(CmdPushDataEXT)
    UNKNOWN(CmdPushDescriptorSet)
    UNKNOWN(CmdPushDescriptorSet2)
    UNKNOWN(CmdPushDescriptorSet2KHR)
    UNKNOWN(CmdPushDescriptorSetKHR)
    UNKNOWN(CmdPushDescriptorSetWithTemplate)
    UNKNOWN(CmdPushDescriptorSetWithTemplate2)
    UNKNOWN(CmdPushDescriptorSetWithTemplate2KHR)
    UNKNOWN(CmdPushDescriptorSetWithTemplateKHR)
    UNKNOWN(CmdSetAlphaToCoverageEnableEXT)
    UNKNOWN(CmdSetAlphaToOneEnableEXT)
    UNKNOWN(CmdSetAttachmentFeedbackLoopEnableEXT)
    UNKNOWN(CmdSetCoarseSampleOrderNV)
    UNKNOWN(CmdSetColorBlendAdvancedEXT)
    UNKNOWN(CmdSetColorBlendEnableEXT)
    UNKNOWN(CmdSetColorBlendEquationEXT)
    UNKNOWN(CmdSetColorWriteEnableEXT)
    UNKNOWN(CmdSetColorWriteMaskEXT)
    UNKNOWN(CmdSetConservativeRasterizationModeEXT)
    UNKNOWN(CmdSetCoverageModulationModeNV)
    UNKNOWN(CmdSetCoverageModulationTableEnableNV)
    UNKNOWN(CmdSetCoverageModulationTableNV)
    UNKNOWN(CmdSetCoverageReductionModeNV)
    UNKNOWN(CmdSetCoverageToColorEnableNV)
    UNKNOWN(CmdSetCoverageToColorLocationNV)
    UNKNOWN(CmdSetCullMode)
    UNKNOWN(CmdSetCullModeEXT)
    UNKNOWN(CmdSetDepthBias)
    UNKNOWN(CmdSetDepthBias2EXT)
    UNKNOWN(CmdSetDepthBiasEnable)
    UNKNOWN(CmdSetDepthBiasEnableEXT)
    UNKNOWN(CmdSetDepthBounds)
    UNKNOWN(CmdSetDepthBoundsTestEnable)
    UNKNOWN(CmdSetDepthBoundsTestEnableEXT)
    UNKNOWN(CmdSetDepthClampEnableEXT)
    UNKNOWN(CmdSetDepthClampRangeEXT)
    UNKNOWN(CmdSetDepthClipEnableEXT)
    UNKNOWN(CmdSetDepthClipNegativeOneToOneEXT)
    UNKNOWN(CmdSetDescriptorBufferOffsets2EXT)
    UNKNOWN(CmdSetDescriptorBufferOffsetsEXT)
    UNKNOWN(CmdSetDeviceMask)
    UNKNOWN(CmdSetDeviceMaskKHR)
    UNKNOWN(CmdSetDiscardRectangleEXT)
    UNKNOWN(CmdSetDiscardRectangleEnableEXT)
    UNKNOWN(CmdSetDiscardRectangleModeEXT)
    UNKNOWN(CmdSetExclusiveScissorEnableNV)
    UNKNOWN(CmdSetExclusiveScissorNV)
    UNKNOWN(CmdSetExtraPrimitiveOverestimationSizeEXT)
    UNKNOWN(CmdSetFragmentShadingRateEnumNV)
    UNKNOWN(CmdSetFragmentShadingRateKHR)
    UNKNOWN(CmdSetFrontFace)
    UNKNOWN(CmdSetFrontFaceEXT)
    UNKNOWN(CmdSetLineRasterizationModeEXT)
    UNKNOWN(CmdSetLineStipple)
    UNKNOWN(CmdSetLineStippleEXT)
    UNKNOWN(CmdSetLineStippleEnableEXT)
    UNKNOWN(CmdSetLineStippleKHR)
    UNKNOWN(CmdSetLineWidth)
    UNKNOWN(CmdSetLogicOpEXT)
    UNKNOWN(CmdSetLogicOpEnableEXT)
    UNKNOWN(CmdSetPatchControlPointsEXT)
    UNKNOWN(CmdSetPolygonModeEXT)
    UNKNOWN(CmdSetPrimitiveRestartEnable)
    UNKNOWN(CmdSetPrimitiveRestartEnableEXT)
    UNKNOWN(CmdSetPrimitiveRestartIndexEXT)
    UNKNOWN(CmdSetPrimitiveTopology)
    UNKNOWN(CmdSetPrimitiveTopologyEXT)
    UNKNOWN(CmdSetProvokingVertexModeEXT)
    UNKNOWN(CmdSetRasterizationSamplesEXT)
    UNKNOWN(CmdSetRasterizationStreamEXT)
    UNKNOWN(CmdSetRasterizerDiscardEnable)
    UNKNOWN(CmdSetRasterizerDiscardEnableEXT)
    UNKNOWN(CmdSetRayTracingPipelineStackSizeKHR)
    UNKNOWN(CmdSetRenderingAttachmentLocations)
    UNKNOWN(CmdSetRenderingAttachmentLocationsKHR)
    UNKNOWN(CmdSetRenderingInputAttachmentIndices)
    UNKNOWN(CmdSetRenderingInputAttachmentIndicesKHR)
    UNKNOWN(CmdSetRepresentativeFragmentTestEnableNV)
    UNKNOWN(CmdSetSampleLocationsEXT)
    UNKNOWN(CmdSetSampleLocationsEnableEXT)
    UNKNOWN(CmdSetSampleMaskEXT)
    UNKNOWN(CmdSetShadingRateImageEnableNV)
    UNKNOWN(CmdSetStencilCompareMask)
    UNKNOWN(CmdSetStencilOp)
    UNKNOWN(CmdSetStencilOpEXT)
    UNKNOWN(CmdSetStencilReference)
    UNKNOWN(CmdSetStencilWriteMask)
    UNKNOWN(CmdSetTessellationDomainOriginEXT)
    UNKNOWN(CmdSetVertexInputEXT)
    UNKNOWN(CmdSetViewportShadingRatePaletteNV)
    UNKNOWN(CmdSetViewportSwizzleNV)
    UNKNOWN(CmdSetViewportWScalingEnableNV)
    UNKNOWN(CmdSetViewportWScalingNV)
#undef UNKNOWN
    return real;
}
}
