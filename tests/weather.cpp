#include "shader/rain.h"
#include "shader/patch.h"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.h>
#include <iostream>

using ef::u32;
namespace {
// The two loads deliberately share the same image variable. The
// game's Depth operand is 2, unlike the auxiliary glow and mask images.
constexpr auto source=R"(
OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %uv %color %aux %map
OpExecutionMode %main OriginUpperLeft
%file = OpString "weather"
OpDecorate %uv Location 0
OpDecorate %color Location 0
OpDecorate %aux Location 1
OpDecorate %map DescriptorSet 0
OpDecorate %map Binding 7
%void = OpTypeVoid
%entry = OpTypeFunction %void
%int = OpTypeInt 32 1
%local = OpTypePointer Function %int
%bool = OpTypeBool
%stop = OpConstantTrue %bool
%float = OpTypeFloat 32
%f2 = OpTypeVector %float 2
%f4 = OpTypeVector %float 4
%i2 = OpTypeVector %int 2
%zero = OpConstant %int 0
%coords = OpConstantComposite %i2 %zero %zero
%image = OpTypeImage %float 2D 2 0 0 1 Unknown
%ptr = OpTypePointer UniformConstant %image
%in = OpTypePointer Input %f2
%out = OpTypePointer Output %f4
%uv = OpVariable %in Input
%color = OpVariable %out Output
%aux = OpVariable %out Output
%map = OpVariable %ptr UniformConstant
%other = OpFunction %void None %entry
%other_block = OpLabel
OpReturn
OpFunctionEnd
%main = OpFunction %void None %entry
%block = OpLabel
OpLine %file 1 1
%scratch = OpVariable %local Function
OpNoLine
%801 = OpLoad %image %map
%a = OpImageFetch %f4 %801 %coords Lod %zero
OpStore %color %a
%second = OpLoad %image %map
%b = OpImageFetch %f4 %second %coords Lod %zero
OpStore %aux %b
OpSelectionMerge %finish None
OpBranchConditional %stop %early %finish
%early = OpLabel
OpReturn
%finish = OpLabel
OpReturn
OpFunctionEnd
)";

std::vector<u32> loads(const std::vector<u32> &words) {
    std::vector<u32> result;
    for (size_t pos=5;pos<words.size();pos+=words[pos]>>16)
        if ((words[pos]&0xffff)==SpvOpLoad) result.push_back(u32(pos));
    return result;
}

// One cutout call after the entry locals and one glow call at each
// normal exit. No other function should acquire a call.
bool calls(const ef::Patched &patch) {
    auto &words=patch.words;
    u32 main=0,function=0,previous=0,cutouts=0,glows=0;
    for (size_t pos=5;pos<words.size();pos+=words[pos]>>16) {
        auto op=words[pos]&0xffff;
        if (op==SpvOpEntryPoint) main=words[pos+2];
        if (op==SpvOpFunction) function=words[pos+2];
        if (op==SpvOpFunctionCall) {
            if (function!=main) return false;
            auto next=words[pos+(words[pos]>>16)]&0xffff;
            if (previous==SpvOpNoLine && next==SpvOpLoad) ++cutouts;
            else if (next==SpvOpReturn) ++glows;
            else return false;
        }
        previous=op;
    }
    return cutouts==unsigned(patch.mask) && glows==2u*patch.glow;
}
}

int main() {
    using enum ef::FragmentMode;
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_2);
    std::vector<u32> words;
    if (!tools.Assemble(source,&words,SPV_TEXT_TO_BINARY_OPTION_PRESERVE_NUMERIC_IDS) ||
        !tools.Validate(words)) return 1;
    auto original=loads(words);
    if (original.size()!=2) return 2;
    ef::RainSample selected{0,words[original[0]+3],original[0]};
    for (auto mode:{Rain,Glow,Cutout,MaskedGlow}) {
        std::string error;
        auto result=ef::material_fragment(words,4,mode,error,&selected);
        if (result.words.empty() || !tools.Validate(result.words)) {
            std::cerr<<"Rain variant failed: "<<error<<'\n';
            return 3;
        }
        auto patched=loads(result.words);
        if (patched.size()<2) return 4;
        if (result.words[patched[0]+2]!=801 || !calls(result)) return 8;
        u32 first=result.words[patched[0]+3],second=result.words[patched[1]+3];
        if (first==second) return 5;
        u32 replacement=0,game=0;
        for (size_t i=5;i<result.words.size();i+=result.words[i]>>16) {
            const auto *p=result.words.data()+i;
            if ((p[0]&0xffff)!=SpvOpDecorate || p[2]!=SpvDecorationBinding) continue;
            if (p[1]==first) replacement=p[3];
            if (p[1]==second) game=p[3];
        }
        if (replacement!=3 || game!=7) return 6;
    }
    std::string error;
    selected.loadWord+=1;
    if (!ef::material_fragment(words,4,Rain,error,&selected).words.empty()) return 7;
    std::string early=source;
    early.insert(early.find("%file ="),"OpExecutionMode %main EarlyFragmentTests\n");
    if (!tools.Assemble(early,&words) || !tools.Validate(words)) return 9;
    if (!ef::material_fragment(words,4,Cutout,error).words.empty() ||
        !ef::material_fragment(words,4,MaskedGlow,error).words.empty() ||
        ef::material_fragment(words,4,Glow,error).words.empty()) return 10;
}
