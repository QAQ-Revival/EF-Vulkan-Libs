#include "tile.h"
#include <spirv/unified1/spirv.h>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv-tools/libspirv.hpp>
#include <string_view>

namespace ef::ttl {
namespace {
bool decoration(std::uint32_t value) {
    switch (value) {
    case SpvDecorationRelaxedPrecision: case SpvDecorationBlock:
    case SpvDecorationRowMajor: case SpvDecorationColMajor: case SpvDecorationMatrixStride:
    case SpvDecorationArrayStride: case SpvDecorationOffset: case SpvDecorationBinding:
    case SpvDecorationDescriptorSet: case SpvDecorationLocation: case SpvDecorationComponent:
    case SpvDecorationNoPerspective: case SpvDecorationFlat: case SpvDecorationInvariant:
    case SpvDecorationNoContraction: return true;
    default: return false;
    }
}

bool arithmetic(std::uint32_t operation) {
    switch (operation) {
    case GLSLstd450NMin: case GLSLstd450NMax:
    case GLSLstd450FAbs: case GLSLstd450FClamp: case GLSLstd450FMax: case GLSLstd450FMin:
    case GLSLstd450Floor: case GLSLstd450Ceil: case GLSLstd450Fract: case GLSLstd450Fma:
    case GLSLstd450FMix: case GLSLstd450Sqrt: case GLSLstd450InverseSqrt:
    case GLSLstd450Normalize: case GLSLstd450Length: case GLSLstd450Cross:
    case GLSLstd450Pow: case GLSLstd450Exp2: case GLSLstd450Log2: return true;
    default: return false;
    }
}

bool supported(const std::uint32_t *p) {
    switch (p[0]&65535) {
    case SpvOpCapability: return p[1]==SpvCapabilityShader || p[1]==SpvCapabilityImageQuery;
    case SpvOpEntryPoint: return p[1]==SpvExecutionModelFragment &&
        std::string_view(reinterpret_cast<const char *>(p+3))=="main";
    case SpvOpExecutionMode: return p[2]==SpvExecutionModeOriginUpperLeft;
    case SpvOpDecorate: return decoration(p[2]);
    case SpvOpMemberDecorate: return decoration(p[3]);
    case SpvOpExtInstImport: return std::string_view(reinterpret_cast<const char *>(p+2))=="GLSL.std.450";
    case SpvOpExtInst: return arithmetic(p[4]);
    case SpvOpTypePointer:
        return p[2]==SpvStorageClassInput || p[2]==SpvStorageClassOutput ||
            p[2]==SpvStorageClassFunction || p[2]==SpvStorageClassPrivate ||
            p[2]==SpvStorageClassUniformConstant || p[2]==SpvStorageClassUniform || p[2]==SpvStorageClassPushConstant;
    case SpvOpTypeImage:
        return p[3]==SpvDim2D && !p[5] && !p[6] && p[7]==1;
    case SpvOpName: case SpvOpMemberName: case SpvOpSource: case SpvOpString: case SpvOpLine:
    case SpvOpNoLine: case SpvOpModuleProcessed: case SpvOpMemoryModel:
    case SpvOpTypeVoid: case SpvOpTypeBool: case SpvOpTypeInt: case SpvOpTypeFloat:
    case SpvOpTypeVector: case SpvOpTypeMatrix: case SpvOpTypeArray: case SpvOpTypeStruct:
    case SpvOpTypeFunction: case SpvOpTypeSampler: case SpvOpTypeSampledImage:
    case SpvOpConstant: case SpvOpConstantComposite: case SpvOpConstantTrue: case SpvOpConstantFalse:
    case SpvOpConstantNull: case SpvOpVariable: case SpvOpAccessChain: case SpvOpInBoundsAccessChain:
    case SpvOpLoad: case SpvOpStore: case SpvOpCopyObject: case SpvOpVectorShuffle:
    case SpvOpCompositeConstruct: case SpvOpCompositeInsert: case SpvOpCompositeExtract:
    case SpvOpConvertFToS: case SpvOpConvertFToU: case SpvOpConvertSToF: case SpvOpConvertUToF:
    case SpvOpBitcast: case SpvOpFNegate: case SpvOpFAdd: case SpvOpFSub: case SpvOpFMul:
    case SpvOpFDiv: case SpvOpVectorTimesScalar: case SpvOpDot: case SpvOpIAdd: case SpvOpIMul:
    case SpvOpISub: case SpvOpFOrdLessThan: case SpvOpFOrdGreaterThan: case SpvOpFOrdEqual:
    case SpvOpFOrdGreaterThanEqual: case SpvOpFOrdLessThanEqual: case SpvOpIEqual:
    case SpvOpINotEqual: case SpvOpLogicalAnd: case SpvOpLogicalOr: case SpvOpLogicalNot:
    case SpvOpImage: case SpvOpImageFetch: case SpvOpImageQuerySizeLod: case SpvOpSampledImage:
    case SpvOpImageSampleExplicitLod: case SpvOpImageSampleImplicitLod:
    case SpvOpBranch: case SpvOpBranchConditional: case SpvOpPhi: case SpvOpSelect:
    case SpvOpSelectionMerge: case SpvOpLabel: case SpvOpFunction: case SpvOpFunctionParameter:
    case SpvOpFunctionCall: case SpvOpFunctionEnd: case SpvOpReturn: case SpvOpReturnValue:
    case SpvOpKill: return true;
    default: return false;
    }
}
}

ScreenUse checkLit(std::span<const std::uint32_t> words) {
    if (words.size()<6 || words[0]!=SpvMagicNumber) return ScreenUse::Invalid;
    const auto env=words[1]>=0x10600?SPV_ENV_VULKAN_1_3:words[1]>=0x10400?SPV_ENV_VULKAN_1_2:SPV_ENV_VULKAN_1_1;
    if (!spvtools::SpirvTools(env).Validate(words.data(),words.size())) return ScreenUse::Invalid;
    bool unknown=false,builtin=false;
    unsigned entries=0;
    for (size_t i=5;i<words.size();i+=words[i]>>16) {
        const auto *p=words.data()+i;
        const auto op=p[0]&65535;
        if (op==SpvOpEntryPoint) ++entries;
        const auto deco=op==SpvOpDecorate?2:op==SpvOpMemberDecorate?3:0;
        if (deco && p[deco]==SpvDecorationBuiltIn) {
            if (p[deco+1]==SpvBuiltInFragCoord) return ScreenUse::FragCoord;
            builtin=true;
        }
        if (!supported(p)) unknown=true;
    }
    if (builtin) return ScreenUse::OtherBuiltin;
    if (unknown || entries!=1) return ScreenUse::Unsupported;
    return ScreenUse::Independent;
}
}
