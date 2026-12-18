#include "shader/postfx.h"
#include <spirv-tools/libspirv.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#define CHECK(x) do { if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;} } while(0)

namespace {
// The shape of the game's final pass with its radial blur: the centre tap
// starts a sum, five taps along the blur direction are added, the sum is
// divided by six, then the result is graded through LogC.
const std::string source=R"(
OpCapability Shader
%glsl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %uv %color
OpExecutionMode %main OriginUpperLeft
OpDecorate %uv Location 0
OpDecorate %color Location 0
OpDecorate %tex DescriptorSet 0
OpDecorate %tex Binding 0
OpDecorate %other DescriptorSet 0
OpDecorate %other Binding 2
OpDecorate %smp DescriptorSet 0
OpDecorate %smp Binding 1
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%f = OpTypeFloat 32
%int = OpTypeInt 32 1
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
%tex = OpVariable %pimage UniformConstant
%other = OpVariable %pimage UniformConstant
%smp = OpVariable %psampler UniformConstant
%uv = OpVariable %pin Input
%color = OpVariable %pout Output
%zero = OpConstant %f 0
%one = OpConstant %f 1
%step = OpConstant %f 0.01
%scale = OpConstant %f 5.555555820465087890625
%offset = OpConstant %f 0.3860360085964202880859375
%sixth = OpConstant %f 0.16666667163372039794921875
%sixths = OpConstantComposite %v3 %sixth %sixth %sixth
%i0 = OpConstant %int 0
%i1 = OpConstant %int 1
%i5 = OpConstant %int 5
%main = OpFunction %void None %fn
%entry = OpLabel
%coord = OpLoad %v2 %uv
%t0 = OpLoad %image %tex
%s0 = OpLoad %sampler %smp
%p0 = OpSampledImage %pair %t0 %s0
%c4 = OpImageSampleExplicitLod %v4 %p0 %coord Lod %zero
%centre = OpVectorShuffle %v3 %c4 %c4 0 1 2
OpBranch %header
%header = OpLabel
%sum = OpPhi %v3 %centre %entry %next %body
%i = OpPhi %int %i0 %entry %inc %body
%more = OpSLessThan %bool %i %i5
OpLoopMerge %exit %body None
OpBranchConditional %more %body %exit
%body = OpLabel
%fi = OpConvertSToF %f %i
%d = OpFMul %f %fi %step
%dv = OpCompositeConstruct %v2 %d %d
%at = OpFSub %v2 %coord %dv
%t1 = OpLoad %image %TAPS
%s1 = OpLoad %sampler %smp
%p1 = OpSampledImage %pair %t1 %s1
%tap4 = OpImageSampleExplicitLod %v4 %p1 %at Lod %zero
%tap = OpVectorShuffle %v3 %tap4 %tap4 0 1 2
%next = OpFAdd %v3 %sum %tap
%inc = OpIAdd %int %i %i1
OpBranch %header
%exit = OpLabel
%blur = OpFMul %v3 %sum %sixths
%log = OpVectorTimesScalar %v3 %blur %scale
%lc = OpCompositeConstruct %v3 %offset %offset %offset
%graded = OpFAdd %v3 %log %lc
%out = OpCompositeConstruct %v4 %graded %one
OpStore %color %out
OpReturn
OpFunctionEnd
)";

std::string variant(std::string text,std::string_view from,std::string_view to) {
    for (auto at=text.find(from);at!=text.npos;at=text.find(from,at+to.size())) text.replace(at,from.size(),to);
    return text;
}

std::vector<uint32_t> assemble(const std::string &text) {
    std::vector<uint32_t> words;
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    if (!tools.Assemble(text,&words) || !tools.Validate(words)) throw std::runtime_error("invalid fixture");
    return words;
}

// Optional: tests/postfx <folder of saved .frag.spv>. Prints what is recognised.
int scan(const std::filesystem::path &folder) {
    unsigned files=0,found=0;
    for (const auto &entry:std::filesystem::directory_iterator(folder)) {
        if (entry.path().extension()!=".spv") continue;
        std::ifstream in(entry.path(),std::ios::binary|std::ios::ate);
        std::vector<uint32_t> words(size_t(in.tellg())/4);
        in.seekg(0);
        in.read(reinterpret_cast<char *>(words.data()),std::streamsize(words.size()*4));
        ++files;
        const auto edit=ef::postfx_edit(words);
        if (edit.effect==ef::Postfx::None) continue;
        ++found;
        std::cout<<entry.path().filename().string()<<' '<<ef::postfx_name(edit.effect)<<'\n';
    }
    std::cout<<"scanned="<<files<<" recognised="<<found<<'\n';
    return 0;
}
}

int main(int argc,char **argv) {
    if (argc==2) return scan(argv[1]);
    const auto text=variant(source,"%TAPS","%tex");
    const auto words=assemble(text);
    const auto edit=ef::postfx_edit(words);
    CHECK(edit.effect==ef::Postfx::RadialBlur && edit.words.size()==words.size());
    unsigned changed=0;
    for (size_t i=0;i<words.size();++i) changed+=words[i]!=edit.words[i];
    CHECK(changed==1);
    // Already without the blur, nothing more to remove.
    CHECK(ef::postfx_edit(edit.words).effect==ef::Postfx::None);
    // Other images, other weights or another kind of pass stay untouched.
    CHECK(ef::postfx_edit(assemble(variant(source,"%TAPS","%other"))).effect==ef::Postfx::None);
    CHECK(ef::postfx_edit(assemble(variant(text,"0.16666667163372039794921875","0.2"))).effect==ef::Postfx::None);
    CHECK(ef::postfx_edit(assemble(variant(text,"5.555555820465087890625","5.5"))).effect==ef::Postfx::None);
    std::cout<<"Postfx: radial blur recognised once, edit validated, near misses ignored\n";
    return 0;
}
