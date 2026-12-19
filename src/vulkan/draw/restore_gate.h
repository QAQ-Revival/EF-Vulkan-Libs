#pragma once
#include "restore_trace.h"
#include "vulkan/analysis/luminance_capture.h"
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

// Descriptors supplied without a tracked set can also serve compute. A
// luminance capture cannot replay them, so it leaves such a recording alone.
template<class Fn,bool deviceLookup,int tag> struct Unbound;
template<bool deviceLookup,int tag,class... Args>
struct Unbound<void (VKAPI_PTR *)(VkCommandBuffer,Args...),deviceLookup,tag> {
    using Fn=void (VKAPI_PTR *)(VkCommandBuffer,Args...);
    static inline std::atomic<Fn> next{};
    static void VKAPI_CALL call(VkCommandBuffer cmd,Args... args) {
        invalidateRestore(cmd);
        forget_compute(cmd);
        next.load()(cmd,args...);
    }
    static PFN_vkVoidFunction bind(PFN_vkVoidFunction real) {
        next.store(reinterpret_cast<Fn>(real));
        return reinterpret_cast<PFN_vkVoidFunction>(call);
    }
};

// Depth, stencil and line values: forwarded unchanged. Replays lose their
// proof as before; the HDR scene pass, which leaves these values alone, keeps its own.
template<class Fn,bool deviceLookup,int tag> struct Dynamic;
template<bool deviceLookup,int tag,class... Args>
struct Dynamic<void (VKAPI_PTR *)(VkCommandBuffer,Args...),deviceLookup,tag> {
    using Fn=void (VKAPI_PTR *)(VkCommandBuffer,Args...);
    static inline std::atomic<Fn> next{};
    static void VKAPI_CALL call(VkCommandBuffer cmd,Args... args) {
        invalidateReplay(cmd);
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
#define DYNAMIC(fn) if (!std::strcmp(name,"vk" #fn)) return Dynamic<PFN_vk##fn,deviceLookup,__LINE__>::bind(real);
#define UNBOUND(fn) if (!std::strcmp(name,"vk" #fn)) return Unbound<PFN_vk##fn,deviceLookup,__LINE__>::bind(real);
    UNKNOWN(CmdBeginConditionalRenderingEXT)
    UNKNOWN(CmdBeginConditionalRendering2EXT)
    UNKNOWN(CmdBeginQuery)
    UNKNOWN(CmdBeginQueryIndexedEXT)
    UNKNOWN(CmdBeginTransformFeedbackEXT)
    UNKNOWN(CmdBeginTransformFeedback2EXT)
    UNBOUND(CmdBindDescriptorBufferEmbeddedSamplers2EXT)
    UNBOUND(CmdBindDescriptorBufferEmbeddedSamplersEXT)
    UNBOUND(CmdBindDescriptorBuffersEXT)
    UNKNOWN(CmdBindIndexBuffer3KHR)
    UNKNOWN(CmdBindInvocationMaskHUAWEI)
    UNKNOWN(CmdBindPipelineShaderGroupNV)
    UNBOUND(CmdBindResourceHeapEXT)
    UNBOUND(CmdBindSamplerHeapEXT)
    UNBOUND(CmdBindShadersEXT)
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
    UNBOUND(CmdPushDescriptorSet)
    UNBOUND(CmdPushDescriptorSet2)
    UNBOUND(CmdPushDescriptorSet2KHR)
    UNBOUND(CmdPushDescriptorSetKHR)
    UNBOUND(CmdPushDescriptorSetWithTemplate)
    UNBOUND(CmdPushDescriptorSetWithTemplate2)
    UNBOUND(CmdPushDescriptorSetWithTemplate2KHR)
    UNBOUND(CmdPushDescriptorSetWithTemplateKHR)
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
    DYNAMIC(CmdSetDepthBias)
    DYNAMIC(CmdSetDepthBias2EXT)
    DYNAMIC(CmdSetDepthBiasEnable)
    DYNAMIC(CmdSetDepthBiasEnableEXT)
    DYNAMIC(CmdSetDepthBounds)
    DYNAMIC(CmdSetDepthBoundsTestEnable)
    DYNAMIC(CmdSetDepthBoundsTestEnableEXT)
    UNKNOWN(CmdSetDepthClampEnableEXT)
    UNKNOWN(CmdSetDepthClampRangeEXT)
    UNKNOWN(CmdSetDepthClipEnableEXT)
    UNKNOWN(CmdSetDepthClipNegativeOneToOneEXT)
    UNBOUND(CmdSetDescriptorBufferOffsets2EXT)
    UNBOUND(CmdSetDescriptorBufferOffsetsEXT)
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
    DYNAMIC(CmdSetLineWidth)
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
    DYNAMIC(CmdSetStencilCompareMask)
    DYNAMIC(CmdSetStencilOp)
    DYNAMIC(CmdSetStencilOpEXT)
    DYNAMIC(CmdSetStencilReference)
    DYNAMIC(CmdSetStencilWriteMask)
    UNKNOWN(CmdSetTessellationDomainOriginEXT)
    UNKNOWN(CmdSetVertexInputEXT)
    UNKNOWN(CmdSetViewportShadingRatePaletteNV)
    UNKNOWN(CmdSetViewportSwizzleNV)
    UNKNOWN(CmdSetViewportWScalingEnableNV)
    UNKNOWN(CmdSetViewportWScalingNV)
#undef UNKNOWN
#undef DYNAMIC
#undef UNBOUND
    return real;
}
}
