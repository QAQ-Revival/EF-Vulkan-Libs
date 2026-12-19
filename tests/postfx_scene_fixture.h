#pragma once
#include <string>

// Shared by the SPIR-V edit test and the GPU scene test.
namespace scene_fixture {
// The shape of the game's final pass: an early black exit, exposure, LogC,
// a LUT read at the LogC coordinates, then an encoding of the graded colour.
inline const std::string source=R"(
OpCapability Shader
%glsl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %uv %color
OpExecutionMode %main OriginUpperLeft
OpDecorate %uv Location 0
OpDecorate %color Location 0
OpDecorate %scene DescriptorSet 3
OpDecorate %scene Binding 3
OpDecorate %lut DescriptorSet 3
OpDecorate %lut Binding 2
OpDecorate %user DescriptorSet 3
OpDecorate %user Binding 4
OpDecorate %smp DescriptorSet 3
OpDecorate %smp Binding 1
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%f = OpTypeFloat 32
%v2 = OpTypeVector %f 2
%v3 = OpTypeVector %f 3
%v4 = OpTypeVector %f 4
%image = OpTypeImage %f 2D 0 0 0 1 Unknown
%sampler = OpTypeSampler
%pair = OpTypeSampledImage %image
%pimage = OpTypePointer UniformConstant %image
%psampler = OpTypePointer UniformConstant %sampler
%pin = OpTypePointer Input %v2
%pout = OpTypePointer Output %v4
%scene = OpVariable %pimage UniformConstant
%lut = OpVariable %pimage UniformConstant
%user = OpVariable %pimage UniformConstant
%smp = OpVariable %psampler UniformConstant
%uv = OpVariable %pin Input
%color = OpVariable %pout Output
%zero = OpConstant %f 0
%one = OpConstant %f 1
%half = OpConstant %f 0.5
%scale = OpConstant %f 5.555555820465087890625
%bias = OpConstant %f 0.0479959994554519653320312
%slope = OpConstant %f 0.244160994887351989746094
%offset = OpConstant %f 0.3860360085964202880859375
%biases = OpConstantComposite %v3 %bias %bias %bias
%offsets = OpConstantComposite %v3 %offset %offset %offset
%zeros = OpConstantComposite %v3 %zero %zero %zero
%ones = OpConstantComposite %v3 %one %one %one
%halves = OpConstantComposite %v3 %half %half %half
%black = OpConstantComposite %v4 %zero %zero %zero %one
%main = OpFunction %void None %fn
%entry = OpLabel
%coord = OpLoad %v2 %uv
%u = OpCompositeExtract %f %coord 0
%outside = OpFOrdGreaterThan %bool %u %one
OpSelectionMerge %done None
OpBranchConditional %outside %done %grade
%grade = OpLabel
%t0 = OpLoad %image %scene
%s0 = OpLoad %sampler %smp
%p0 = OpSampledImage %pair %t0 %s0
%c4 = OpImageSampleExplicitLod %v4 %p0 %coord Lod %zero
%c = OpVectorShuffle %v3 %c4 %c4 0 1 2
%exposed = OpVectorTimesScalar %v3 %c %half
%scaled = OpVectorTimesScalar %v3 %exposed %scale
%sum = OpFAdd %v3 %scaled %biases
%positive = OpExtInst %v3 %glsl NMax %sum %zeros
%log = OpExtInst %v3 %glsl Log2 %positive
%sloped = OpVectorTimesScalar %v3 %log %slope
%lc = OpFAdd %v3 %sloped %offsets
%logc = OpExtInst %v3 %glsl FClamp %lc %zeros %ones
%luv = OpVectorShuffle %v2 %logc %logc 0 1
%t1 = OpLoad %image %lut
%s1 = OpLoad %sampler %smp
%p1 = OpSampledImage %pair %t1 %s1
%g4 = OpImageSampleExplicitLod %v4 %p1 %luv Lod %zero
%g = OpVectorShuffle %v3 %g4 %g4 0 1 2
FINAL
%r = OpCompositeExtract %f %graded 0
%gg = OpCompositeExtract %f %graded 1
%b = OpCompositeExtract %f %graded 2
%a = OpCompositeExtract %f %c4 3
%out = OpCompositeConstruct %v4 %r %gg %b %a
OpBranch %done
%done = OpLabel
%result = OpPhi %v4 %black %entry %out %grade
OpStore %color %result
OpReturn
OpFunctionEnd
)";
inline const std::string encode="%graded = OpFMul %v3 %g %g";
// A user LUT graded after the internal one.
inline const std::string userLut=R"(%uuv = OpVectorShuffle %v2 %g %g 0 1
%t2 = OpLoad %image %user
%s2 = OpLoad %sampler %smp
%p2 = OpSampledImage %pair %t2 %s2
%u4 = OpImageSampleExplicitLod %v4 %p2 %uuv Lod %zero
%graded = OpVectorShuffle %v3 %u4 %u4 0 1 2)";
// A flash that mixes the raw scene into the output.
inline const std::string flash="%graded = OpExtInst %v3 %glsl FMix %g %c %halves";

}
