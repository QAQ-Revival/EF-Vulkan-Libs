#include "shader/rain.h"
#include "shader/patch.h"
#include <spirv-tools/libspirv.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using std::string;
using ef::u32;

// Two images deliberately share a binding number in different sets. Preserve
// numeric IDs to check the exact load selected in the original binary.
const string header=R"(
OpCapability Shader
%glsl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %inUV %inP %inW %out0 %out1
OpExecutionMode %main OriginUpperLeft
OpDecorate %inUV Location 0
OpDecorate %inP Location 1
OpDecorate %inW Location 2
OpDecorate %out0 Location 0
OpDecorate %out1 Location 1
OpDecorate %mask DescriptorSet 1
OpDecorate %mask Binding 17
OpDecorate %300 DescriptorSet 2
OpDecorate %300 Binding 17
OpDecorate %third DescriptorSet 2
OpDecorate %third Binding 21
OpDecorate %sampler DescriptorSet 1
OpDecorate %sampler Binding 8
OpDecorate %weather Block
OpMemberDecorate %weather 0 Offset 0
OpDecorate %uniform DescriptorSet 1
OpDecorate %uniform Binding 9
%void = OpTypeVoid
%fn = OpTypeFunction %void
%f = OpTypeFloat 32
%v2 = OpTypeVector %f 2
%v3 = OpTypeVector %f 3
%v4 = OpTypeVector %f 4
%i = OpTypeInt 32 0
%index = OpConstant %i 0
%zero = OpConstant %f 0
%low = OpConstant %f 0.45
%speed = OpConstant %f 0.8
%high = OpConstant %f 1.1
%delta = OpConstant %f 0.005
%blue = OpConstant %f 0.35
%in2 = OpTypePointer Input %v2
%in3 = OpTypePointer Input %v3
%out = OpTypePointer Output %v4
%image = OpTypeImage %f 2D 2 0 0 1 Unknown
%s = OpTypeSampler
%pair = OpTypeSampledImage %image
%pi = OpTypePointer UniformConstant %image
%ps = OpTypePointer UniformConstant %s
%weather = OpTypeStruct %f
%pw = OpTypePointer Uniform %weather
%pf = OpTypePointer Uniform %f
%inUV = OpVariable %in2 Input
%inP = OpVariable %in3 Input
%inW = OpVariable %in3 Input
%out0 = OpVariable %out Output
%out1 = OpVariable %out Output
%mask = OpVariable %pi UniformConstant
%300 = OpVariable %pi UniformConstant
%third = OpVariable %pi UniformConstant
%sampler = OpVariable %ps UniformConstant
%uniform = OpVariable %pw Uniform
%main = OpFunction %void None %fn
%entry = OpLabel
%uv = OpLoad %v2 %inUV
%p = OpLoad %v3 %inP
%w = OpLoad %v3 %inW
%clock = OpAccessChain %pf %uniform %index
%time = OpLoad %f %clock
%state = OpLoad %s %sampler
)";

const string planes=R"(
%rX = OpVectorShuffle %v2 %p %p 2 1
%rY = OpVectorShuffle %v2 %p %p 0 2
%rZ = OpVectorShuffle %v2 %p %p 0 1
%rLoadX = OpLoad %image %300
%rPairX = OpSampledImage %pair %rLoadX %state
%rTexX = OpImageSampleImplicitLod %v4 %rPairX %rX Bias %zero
%rLoadY = OpLoad %image %300
%rPairY = OpSampledImage %pair %rLoadY %state
%rTexY = OpImageSampleImplicitLod %v4 %rPairY %rY Bias %zero
%rLoadZ = OpLoad %image %300
%rPairZ = OpSampledImage %pair %rLoadZ %state
%rTexZ = OpImageSampleImplicitLod %v4 %rPairZ %rZ Bias %zero
%rWX = OpCompositeExtract %f %w 0
%rWY = OpCompositeExtract %f %w 1
%rWZ = OpCompositeExtract %f %w 2
%rA = OpVectorTimesScalar %v4 %rTexX %rWX
%rB = OpVectorTimesScalar %v4 %rTexY %rWY
%rC = OpVectorTimesScalar %v4 %rTexZ %rWZ
%rAB = OpFAdd %v4 %rA %rB
%rMix = OpFAdd %v4 %rAB %rC
%rAlpha = OpCompositeExtract %f %rMix 3
%rStart = OpFSub %f %speed %rAlpha
%rEnd = OpFSub %f %high %rAlpha
%rOther = OpFSub %f %low %rAlpha
%rU = OpExtInst %f %glsl SmoothStep %rStart %rEnd %time
%rV = OpExtInst %f %glsl SmoothStep %rOther %rEnd %time
%rPeak = OpExtInst %f %glsl NMax %rV %rU
%rColor = OpVectorTimesScalar %v4 %rMix %rPeak
OpStore %out0 %rColor
OpStore %out1 %rMix
)";

const string animated=R"(
%t = OpFMul %f %time %speed
%f1 = OpExtInst %f %glsl Fract %t
%offset1 = OpCompositeConstruct %v2 %zero %f1
%uv1 = OpFAdd %v2 %uv %offset1
%301 = OpLoad %image %300
%pair1 = OpSampledImage %pair %301 %state
%base = OpImageSampleImplicitLod %v4 %pair1 %uv1 Bias %zero
%next = OpFAdd %f %t %delta
%f2 = OpExtInst %f %glsl Fract %next
%offset2 = OpCompositeConstruct %v2 %zero %f2
%uv2 = OpFAdd %v2 %uv %offset2
%302 = OpLoad %image %300
%pair2 = OpSampledImage %pair %302 %state
%shift = OpImageSampleImplicitLod %v4 %pair2 %uv2 Bias %zero
%x = OpCompositeExtract %f %base 0
%y = OpCompositeExtract %f %base 1
%a = OpCompositeExtract %f %base 3
%b = OpCompositeExtract %f %shift 3
%combined = OpCompositeConstruct %v4 %x %y %b %a
%303 = OpLoad %image %mask
%pair3 = OpSampledImage %pair %303 %state
%raw = OpImageSampleImplicitLod %v4 %pair3 %uv Bias %zero
%strength = OpCompositeExtract %f %raw 2
%zw = OpVectorShuffle %v2 %combined %combined 2 3
%weight = OpVectorTimesScalar %v2 %zw %strength
%result = OpCompositeConstruct %v4 %weight %uv
OpStore %out0 %result
OpStore %out1 %combined
)";

string change(string s,const string &from,const string &to) {
    auto start=s.find(from);
    if (start==string::npos) throw std::logic_error(from);
    do {
        s.replace(start,from.size(),to);
        start=s.find(from,start+to.size());
    } while (start!=string::npos);
    return s;
}
std::vector<u32> shader(const string &body) {
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    tools.SetMessageConsumer([](auto,auto,auto pos,auto message){std::cerr<<pos.line<<" "<<message<<"\n";});
    std::vector<u32> words;
    if (!tools.Assemble(header+body+"OpReturn\nOpFunctionEnd\n",&words,SPV_TEXT_TO_BINARY_OPTION_PRESERVE_NUMERIC_IDS)
        || !tools.Validate(words)) throw std::runtime_error("Invalid rain fixture");
    return words;
}
bool rejected(const string &body) {
    auto words=shader(body);
    auto stage=ef::reflect(words);
    return ef::rain_texture(words,stage)<0 && !ef::rain_sample(words,stage);
}
}

int main() {
    auto other=change(change(planes,"%300","%mask"),"%r","%other");
    auto blue=change(change(other,"%otherMix 3","%otherMix 2"),"%low %otherAlpha","%blue %otherAlpha");
    auto words=shader(blue+planes);
    auto stage=ef::reflect(words);
    if (ef::rain_texture(words,stage)!=1 || ef::rain_sample(words,stage)) return 1;
    if (!rejected(blue) || !rejected(other+planes)) return 2;
    if (!rejected(change(planes,"%rMix 3","%rMix 2")) ||
        !rejected(change(planes,"%low %rAlpha","%blue %rAlpha"))) return 3;
    if (!rejected(change(planes,"%p %p 2 1","%p %p 0 1")) ||
        !rejected(change(planes,"%rTexX %rWX","%rTexX %rWZ"))) return 4;
    if (!rejected(planes+"%extra = OpLoad %image %300\n")) return 5;
    stage.outputs=1;
    if (ef::rain_texture(words,stage)>=0) return 6;

    words=shader(animated);
    stage=ef::reflect(words);
    auto tap=ef::rain_sample(words,stage);
    if (!tap || tap->texture!=1 || tap->variable!=300 || ef::rain_texture(words,stage)>=0) return 7;
    auto pos=tap->loadWord;
    if (pos+3>=words.size() || (words[pos]>>16)!=4 || words[pos+2]!=301 || words[pos+3]!=300) return 8;
    if (!rejected(change(animated,"%pair %302","%pair %301")) ||
        !rejected(change(animated,"%pair2 %uv2","%pair1 %uv2"))) return 9;
    if (!rejected(change(animated,"%t %delta","%t %blue")) ||
        !rejected(change(animated,"%time %speed","%time %low"))) return 10;
    if (!rejected(change(animated,"%pair3 %uv Bias","%pair3 %uv1 Bias")) ||
        !rejected(change(animated,"%shift 3","%shift 2"))) return 11;
    stage.t.push_back(stage.t[1]);
    if (ef::rain_sample(words,stage)) return 12;
    if (!rejected(change(other,"%mask","%third")+animated)) return 13;
    auto another=change(animated,"%next = OpFAdd",R"(
        %extra = OpLoad %image %300
        %other = OpSampledImage %pair %extra %state
        %lookup = OpImageSampleImplicitLod %v4 %other %uv1 Bias %zero
        %next = OpFAdd)");
    if (!rejected(another+R"(
        %red = OpCompositeExtract %f %lookup 0
        %green = OpCompositeExtract %f %lookup 1
        %alpha = OpCompositeExtract %f %lookup 3
        %again = OpCompositeConstruct %v4 %red %green %b %alpha
        %zw2 = OpVectorShuffle %v2 %again %again 2 3
        %weight2 = OpVectorTimesScalar %v2 %zw2 %strength
        %result2 = OpCompositeConstruct %v4 %weight2 %uv
        OpStore %out0 %result2
    )")) return 14;

    // The two scrolling taps start on one descriptor. After rewriting, the
    // shifted alpha and unshifted mask must still read their game images.
    string error;
    auto patched=ef::material_fragment(words,3,ef::FragmentMode::Rain,error,&*tap);
    if (patched.words.empty()) {std::cerr<<error<<"\n";return 15;}
    auto layout=ef::reflect(patched.words);
    if (layout.sampled.size()!=3) return 16;
    auto &base=layout.t[layout.sampled[0]], &shift=layout.t[layout.sampled[1]], &mask=layout.t[layout.sampled[2]];
    if (base.set!=3 || shift.set!=2 || shift.binding!=17 || mask.set!=1 || mask.binding!=17) return 17;
}
