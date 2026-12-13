#pragma once
#include "camera_fixture.h"
#include "shader/camera_fade.h"
#include "shader/rain.h"

namespace ttl_test {
// Synthetic fragment using the repository's existing camera-fade fixture.
// The blue result distinguishes the redirected first tap from the second.
inline std::vector<std::uint32_t> weather() {
    auto program=camera_fixture::source;
    auto replace=[&](std::string_view needle,std::string_view text) {
        program.replace(program.find(needle),needle.size(),text);
    };
    replace("%state DescriptorSet 0","%state DescriptorSet 1");
    replace("%void = OpTypeVoid",R"(
OpDecorate %tint DescriptorSet 1
OpDecorate %tint Binding 0
OpDecorate %factor DescriptorSet 1
OpDecorate %factor Binding 1
OpDecorate %sampler DescriptorSet 1
OpDecorate %sampler Binding 2
OpDecorate %rain DescriptorSet 1
OpDecorate %rain Binding 3
OpDecorate %diffuse DescriptorSet 1
OpDecorate %diffuse Binding 5
%void = OpTypeVoid)");
    replace("%main = OpFunction",R"(
%tint = OpVariable %uniform Uniform
%i3 = OpConstant %i 3
%unit = OpConstant %f 0.0009765625
%speed = OpConstant %f 0.8
%delta = OpConstant %f 0.005
%texture = OpTypeImage %f 2D 0 0 0 1 Unknown
%samplerType = OpTypeSampler
%pair = OpTypeSampledImage %texture
%texptr = OpTypePointer UniformConstant %texture
%samptr = OpTypePointer UniformConstant %samplerType
%pairptr = OpTypePointer UniformConstant %pair
%sampler = OpVariable %samptr UniformConstant
%rain = OpVariable %texptr UniformConstant
%factor = OpVariable %texptr UniformConstant
%diffuse = OpVariable %pairptr UniformConstant
%main = OpFunction)");
    replace("OpStore %color %white",R"(
%timePtr = OpAccessChain %scalar %tint %i0 %i3
%time = OpLoad %f %timePtr
%s = OpLoad %samplerType %sampler
%t = OpFMul %f %time %speed
%q1 = OpExtInst %f %glsl Fract %t
%step1 = OpCompositeConstruct %v2 %zero %q1
%uv1 = OpFAdd %v2 %coord %step1
%img1 = OpLoad %texture %rain
%p1 = OpSampledImage %pair %img1 %s
%tap1 = OpImageSampleImplicitLod %v4 %p1 %uv1 Bias %zero
%t2 = OpFAdd %f %t %delta
%q2 = OpExtInst %f %glsl Fract %t2
%step2 = OpCompositeConstruct %v2 %zero %q2
%uv2 = OpFAdd %v2 %coord %step2
%img2 = OpLoad %texture %rain
%p2 = OpSampledImage %pair %img2 %s
%tap2 = OpImageSampleImplicitLod %v4 %p2 %uv2 Bias %zero
%red = OpCompositeExtract %f %tap1 0
%green = OpCompositeExtract %f %tap1 1
%alpha1 = OpCompositeExtract %f %tap1 3
%alpha2 = OpCompositeExtract %f %tap2 3
%channels = OpCompositeConstruct %v4 %red %green %alpha2 %alpha1
%img3 = OpLoad %texture %factor
%p3 = OpSampledImage %pair %img3 %s
%tap3 = OpImageSampleImplicitLod %v4 %p3 %coord Bias %zero
%strength = OpCompositeExtract %f %tap3 2
%zw = OpVectorShuffle %v2 %channels %channels 2 3
%weighted = OpVectorTimesScalar %v2 %zw %strength
%keep = OpCompositeExtract %f %weighted 0
%redirect = OpCompositeExtract %f %weighted 1
%diffuseSampler = OpLoad %pair %diffuse
%albedo = OpImageSampleImplicitLod %v4 %diffuseSampler %coord
%r = OpCompositeExtract %f %albedo 0
%payload = OpVectorTimesScalar %v2 %floor %unit
%x = OpCompositeExtract %f %payload 0
%y = OpCompositeExtract %f %payload 1
%tx = OpAccessChain %scalar %tint %i0 %i0
%ty = OpAccessChain %scalar %tint %i0 %i1
%tz = OpAccessChain %scalar %tint %i0 %i2
%cx = OpLoad %f %tx
%cy = OpLoad %f %ty
%cz = OpLoad %f %tz
%add = OpFAdd %f %x %cx
%mul = OpFMul %f %y %cy
%rr = OpFAdd %f %add %r
%gg = OpFAdd %f %mul %keep
%bb = OpFAdd %f %cz %redirect
%final = OpCompositeConstruct %v4 %rr %gg %bb %one
OpStore %color %final)");
    return camera_fixture::assemble(program);
}
}
