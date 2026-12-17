#include "shader/predicates.h"
#include <spirv-tools/libspirv.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ef;
const char *prefix=R"(
OpCapability Shader
%glsl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %uv %dest
OpExecutionMode %main OriginUpperLeft
OpDecorate %uv Location 0
OpDecorate %dest Location 0
OpDecorate %texture DescriptorSet 0
OpDecorate %texture Binding 3
OpDecorate %sampler DescriptorSet 0
OpDecorate %sampler Binding 4
%void = OpTypeVoid
%fn = OpTypeFunction %void
%float = OpTypeFloat 32
%bool = OpTypeBool
%vec2 = OpTypeVector %float 2
%vec4 = OpTypeVector %float 4
%in = OpTypePointer Input %vec2
%out = OpTypePointer Output %vec4
%image = OpTypeImage %float 2D 0 0 0 1 Unknown
%pair = OpTypeSampledImage %image
%s = OpTypeSampler
%texPtr = OpTypePointer UniformConstant %image
%samPtr = OpTypePointer UniformConstant %s
%half = OpConstant %float 0.5
%k = OpConstantComposite %vec4 %half %half %half %half
%uv = OpVariable %in Input
%dest = OpVariable %out Output
%texture = OpVariable %texPtr UniformConstant
%sampler = OpVariable %samPtr UniformConstant
%main = OpFunction %void None %fn
%entry = OpLabel
%xy = OpLoad %vec2 %uv
%im = OpLoad %image %texture
%sm = OpLoad %s %sampler
%ts = OpSampledImage %pair %im %sm
%a = OpImageSampleImplicitLod %vec4 %ts %xy
)";

void check(u32 expected,const std::string &body) {
    const auto text=prefix+body+"\nOpStore %dest %output\nOpReturn\nOpFunctionEnd\n";
    std::vector<u32> words;
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    tools.SetMessageConsumer([](auto,const char *,auto &pos,const char *message) {
        std::cerr<<pos.index<<": "<<message<<"\n";
    });
    if (!tools.Assemble(text,&words) || !tools.Validate(words)) throw std::runtime_error("fixture");
    const auto samples=direct_samples(words,reflect(words));
    if (samples.size()!=1 || samples[0].slot!=0 || samples[0].channels!=expected) {
        std::cerr<<"expected "<<expected<<" got "<<(samples.empty()?99:samples[0].channels)<<"\n"<<body<<"\n";
        throw std::runtime_error("wrong mask");
    }
}

std::string merge(int lane) {
    return R"(
%mixed = OpExtInst %vec4 %glsl FMix %a %k %k
%scaled = OpFMul %vec4 %mixed %k
%u = OpCompositeExtract %float %xy 0
%flag = OpFOrdGreaterThan %bool %u %half
%left = OpCompositeInsert %vec4 %half %scaled 3
OpSelectionMerge %join None
OpBranchConditional %flag %one %two
%one = OpLabel
OpBranch %join
%two = OpLabel
%right = OpCompositeInsert %vec4 %u %scaled )"+std::to_string(lane)+R"(
OpBranch %join
%join = OpLabel
%output = OpPhi %vec4 %left %one %right %two
)";
}
}

int main() {
    try {
        check(3,"%output = OpCompositeInsert %vec4 %half %a 3");
        check(4,R"(
%alpha = OpCompositeExtract %float %a 3
%output = OpCompositeInsert %vec4 %alpha %a 3
)");
        check(2,R"(
%scaled = OpFMul %vec4 %a %k
%output = OpVectorShuffle %vec4 %xy %scaled 0 1 2 5
)");
        check(1,R"(
%replaced = OpCompositeInsert %vec4 %half %a 3
%output = OpVectorShuffle %vec4 %replaced %replaced 3 1 3 5
)");
        check(3,merge(3));
        check(0,merge(2));
        check(0,R"(
%dot = OpDot %float %a %k
%output = OpCompositeConstruct %vec4 %dot %dot %dot %dot
)");
        check(0,R"(
%b = OpImageSampleImplicitLod %vec4 %ts %xy
%output = OpFMul %vec4 %a %b
)");
        std::cout<<"insert=3 read-before-overwrite=4 shuffle=2 merge=3 unknown=blocked\n";
    } catch (const std::exception &e) {std::cerr<<e.what()<<"\n";return 1;}
}
