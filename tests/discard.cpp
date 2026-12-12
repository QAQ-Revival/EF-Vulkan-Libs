#include "shader/discard.h"
#include <spirv-tools/libspirv.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using std::string;

// Original, unpatched fragment. Declare the mask second, sample it first,
// and share its binding number with a different set.
const string face=R"(
OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %uv %front %out0 %out1 %out2 %out3 %out4
OpExecutionMode %main OriginUpperLeft
OpDecorate %uv Location 0
OpDecorate %front BuiltIn FrontFacing
OpDecorate %out0 Location 0
OpDecorate %out1 Location 1
OpDecorate %out2 Location 2
OpDecorate %out3 Location 3
OpDecorate %out4 Location 4
OpDecorate %scene Block
OpMemberDecorate %scene 0 Offset 416
OpDecorate %material Block
OpMemberDecorate %material 0 Offset 36
OpMemberDecorate %material 1 Offset 96
OpMemberDecorate %material 2 Offset 192
OpDecorate %globals DescriptorSet 0
OpDecorate %globals Binding 7
OpDecorate %surface DescriptorSet 1
OpDecorate %surface Binding 5
OpDecorate %diffuse DescriptorSet 1
OpDecorate %diffuse Binding 17
OpDecorate %mask DescriptorSet 2
OpDecorate %mask Binding 17
OpDecorate %normal DescriptorSet 1
OpDecorate %normal Binding 9
OpDecorate %sampler DescriptorSet 0
OpDecorate %sampler Binding 3
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%f = OpTypeFloat 32
%v2 = OpTypeVector %f 2
%v3 = OpTypeVector %f 3
%v4 = OpTypeVector %f 4
%i = OpTypeInt 32 0
%i0 = OpConstant %i 0
%i1 = OpConstant %i 1
%i2 = OpConstant %i 2
%i3 = OpConstant %i 3
%zero = OpConstant %f 0
%one = OpConstant %f 1
%face = OpConstant %f 0.4
%black = OpConstantComposite %v4 %zero %zero %zero %zero
%pin = OpTypePointer Input %v2
%pbool = OpTypePointer Input %bool
%pout = OpTypePointer Output %v4
%scene = OpTypeStruct %f
%material = OpTypeStruct %f %v4 %f
%pScene = OpTypePointer Uniform %scene
%pMat = OpTypePointer Uniform %material
%scalar = OpTypePointer Uniform %f
%vec = OpTypePointer Uniform %v4
%image = OpTypeImage %f 2D 2 0 0 1 Unknown
%s = OpTypeSampler
%pair = OpTypeSampledImage %image
%pi = OpTypePointer UniformConstant %image
%ps = OpTypePointer UniformConstant %s
%uv = OpVariable %pin Input
%front = OpVariable %pbool Input
%out0 = OpVariable %pout Output
%out1 = OpVariable %pout Output
%out2 = OpVariable %pout Output
%out3 = OpVariable %pout Output
%out4 = OpVariable %pout Output
%globals = OpVariable %pScene Uniform
%surface = OpVariable %pMat Uniform
%diffuse = OpVariable %pi UniformConstant
%mask = OpVariable %pi UniformConstant
%normal = OpVariable %pi UniformConstant
%sampler = OpVariable %ps UniformConstant
%main = OpFunction %void None %fn
%entry = OpLabel
%coord = OpLoad %v2 %uv
%facing = OpLoad %bool %front
%state = OpLoad %s %sampler
%biasPtr = OpAccessChain %scalar %globals %i0
%bias = OpLoad %f %biasPtr
%m = OpLoad %image %mask
%pm = OpSampledImage %pair %m %state
%maskTexel = OpImageSampleImplicitLod %v4 %pm %coord Bias %bias
%red = OpCompositeExtract %f %maskTexel 0
%gatePtr = OpAccessChain %scalar %surface %i2
%gate = OpLoad %f %gatePtr
%distance = OpFSub %f %red %gate
%hidden = OpFOrdLessThan %bool %distance %zero
OpSelectionMerge %visible None
OpBranchConditional %hidden %kill %visible
%kill = OpLabel
OpKill
%visible = OpLabel
%d = OpLoad %image %diffuse
%pd = OpSampledImage %pair %d %state
%color = OpImageSampleImplicitLod %v4 %pd %coord Bias %bias
%n = OpLoad %image %normal
%pn = OpSampledImage %pair %n %state
%norm = OpImageSampleImplicitLod %v4 %pn %coord Bias %bias
%tintPtr = OpAccessChain %vec %surface %i1
%tint = OpLoad %v4 %tintPtr
%rgb = OpVectorShuffle %v3 %color %color 0 1 2
%scale = OpVectorShuffle %v3 %tint %tint 0 1 2
%product = OpFMul %v3 %rgb %scale
%mix = OpVectorShuffle %v4 %black %product 4 5 6 3
%final = OpCompositeInsert %v4 %one %mix 3
%side = OpSelect %f %facing %one %zero
%oriented = OpCompositeInsert %v4 %side %norm 2
%tag = OpCompositeInsert %v4 %face %oriented 3
OpStore %out0 %black
OpStore %out1 %tag
OpStore %out2 %black
OpStore %out3 %norm
OpStore %out4 %final
OpReturn
OpFunctionEnd
)";

const string alpha=R"(
%aPtr = OpAccessChain %scalar %surface %i1 %i3
%opacity = OpLoad %f %aPtr
%alpha = OpCompositeExtract %f %color 3
%coverage = OpFMul %f %alpha %opacity
%minimumPtr = OpAccessChain %scalar %surface %i0
%minimum = OpLoad %f %minimumPtr
%diff = OpFSub %f %coverage %minimum
%clip = OpFOrdLessThan %bool %diff %zero
OpSelectionMerge %kept None
OpBranchConditional %clip %remove %kept
%remove = OpLabel
OpKill
%kept = OpLabel
)";

string change(string text,const string &before,const string &after) {
    text.replace(text.find(before),before.size(),after);
    return text;
}
int slot(const string &source) {
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    tools.SetMessageConsumer([](auto,auto,auto pos,auto message){std::cerr<<pos.line<<" "<<message<<"\n";});
    std::vector<ef::u32> words;
    if (!tools.Assemble(source,&words) || !tools.Validate(words)) throw std::runtime_error("Invalid shadow fixture");
    return ef::discard_texture(words,ef::reflect(words));
}
}

int main() {
    if (slot(face)!=1) return 1;
    auto blended=change(face,"%tintPtr =",alpha+"%tintPtr =");
    if (slot(blended)!=1 || slot(change(blended,"%color 3","%color 0"))!=-1) return 2;
    if (slot(change(face,"%maskTexel 0","%maskTexel 3"))!=-1 ||
        slot(change(face,"%red %gate","%gate %red"))!=-1) return 3;
    if (slot(change(face,"Offset 192","Offset 196"))!=-1 ||
        slot(change(face,"Offset 416","Offset 432"))!=-1) return 4;
    if (slot(change(face,"%uv Location 0","%uv Location 3"))!=-1 ||
        slot(change(face,"%pn %coord Bias %bias","%pn %coord Bias %zero"))!=-1) return 5;
    if (slot(change(face,"%visible = OpLabel","%visible = OpLabel\n%extra = OpLoad %image %mask"))!=-1 ||
        slot(change(face,"%image %normal","%image %mask"))!=-1) return 6;
    if (slot(change(face,"%f 0.4","%f 0.7"))!=-1) return 7;
    auto lod=change(face,"%uv %front","%uv %front %position");
    lod=change(lod,"OpDecorate %uv","OpDecorate %position BuiltIn FragCoord\nOpDecorate %uv");
    lod=change(lod,"%uv = OpVariable","%pos = OpTypePointer Input %v4\n%position = OpVariable %pos Input\n%uv = OpVariable");
    if (slot(lod)!=-1) return 8;
}
