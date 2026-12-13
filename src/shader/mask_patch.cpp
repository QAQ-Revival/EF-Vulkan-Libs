#include "mask_patch.h"
#include "predicates.h"
#include "regex.h"
#include <spirv/unified1/spirv.h>
#include <charconv>
#include <algorithm>

namespace ef {
bool mask_matches(std::span<const u32> code,const Interface &pixel,const ShaderRule &rule) {
    if (!rule.mask || pixel.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || pixel.complexIO ||
        rule.mask->location>=pixel.inputFormat.size()) return false;
    auto format=pixel.inputFormat[rule.mask->location];
    if (format!=VK_FORMAT_R32G32_SFLOAT && format!=VK_FORMAT_R32G32B32A32_SFLOAT) return false;
    std::vector<u32> modified;
    std::vector<u32> inputs;
    for (size_t at=5;at<code.size();at+=code[at]>>16) {
        const auto p=code.data()+at;
        auto n=p[0]>>16,op=p[0]&65535;
        if (!n || n>code.size()-at) return false;
        if (op==SpvOpFunction) break;
        if (op==SpvOpExecutionMode && n>=3 && p[2]==SpvExecutionModeEarlyFragmentTests) return false;
        if (op==SpvOpDecorate && n>=3 && (p[2]==SpvDecorationComponent || p[2]==SpvDecorationIndex))
            return false;
        if (op==SpvOpDecorate && n>=3 && (p[2]==SpvDecorationFlat || p[2]==SpvDecorationNoPerspective ||
            p[2]==SpvDecorationCentroid || p[2]==SpvDecorationSample)) modified.push_back(p[1]);
        if (op==SpvOpDecorate && n==4 && p[2]==SpvDecorationLocation && p[3]==rule.mask->location)
            inputs.push_back(p[1]);
        if (op==SpvOpVariable && n>=4 && p[3]==SpvStorageClassInput &&
            std::find(inputs.begin(),inputs.end(),p[2])!=inputs.end() &&
            std::find(modified.begin(),modified.end(),p[2])!=modified.end()) return false;
    }
    // The input declaration is v1 in DXBC when position occupies v0.
    // Require the original header regex to pass and preserve every byte.
    const auto header=shader_declarations(pixel,true)+"dcl_temps 1\n";
    auto projected=header;
    return apply_pattern(projected,rule.pattern,"${header}") && projected==header;
}

bool insert_mask(std::string &text,const MaskRule &mask,size_t group) {
    const auto loc="%zz_in_loc"+std::to_string(mask.location);
    const auto input=loc+" = OpVariable %zz_ptr_Input_v";
    const bool two=text.find(input+"2float Input\n")!=text.npos;
    if (!two && text.find(input+"4float Input\n")==text.npos) return false;
    const auto globals=text.find("@zz_globals\n");
    if (globals==text.npos || text.find("@zz_entry\n")==text.npos) return false;
    char number[48];
    auto result=std::to_chars(number,number+sizeof(number),mask.threshold);
    if (result.ec!=std::errc{}) return false;
    // The last, private vec4 identifies the CPU-selected rule. Never expose
    // it as an addressable script parameter or alias the script's t61.
    std::string constants="%M_zero = OpConstant %zz_int 0\n%M_row = OpConstant %zz_int 256\n"
        "%M_group = OpConstant %zz_float "+std::to_string(group)+"\n"
        "%M_limit = OpConstant %zz_float "+std::string(number,result.ptr)+"\n";
    std::string commands=R"(
%M_ptr = OpAccessChain %zz_ptr_Uniform_v4float %IniParams %M_zero %M_row
%M_control = OpLoad %zz_v4float %M_ptr
%M_value = OpCompositeExtract %zz_float %M_control 0
%M_active = OpFOrdEqual %zz_bool %M_value %M_group
OpSelectionMerge %M_done None
OpBranchConditional %M_active %M_sample %M_done
%M_sample = OpLabel
)";
    if (two) commands+="%M_uv = OpLoad %zz_v2float "+loc+"\n";
    else commands+="%M_uv4 = OpLoad %zz_v4float "+loc+"\n%M_uv = OpVectorShuffle %zz_v2float %M_uv4 %M_uv4 0 1\n";
    commands+=R"(%M_image = OpLoad %zz_image2d_float %ef_mask
%M_size = OpImageQuerySizeLod %zz_v2int %M_image %M_zero
%M_scale = OpConvertSToF %zz_v2float %M_size
%M_fraction = OpExtInst %zz_v2float %zz_glsl Fract %M_uv
%M_texel = OpFMul %zz_v2float %M_fraction %M_scale
%M_xy = OpConvertFToU %zz_v2uint %M_texel
%M_rgba = OpImageFetch %zz_v4float %M_image %M_xy Lod %M_zero
%M_channel = OpCompositeExtract %zz_float %M_rgba )"+std::to_string(mask.channel)+R"(
%M_hidden = OpFOrdLessThan %zz_bool %M_channel %M_limit
OpSelectionMerge %M_end None
OpBranchConditional %M_hidden %M_kill %M_end
%M_kill = OpLabel
OpKill
%M_end = OpLabel
OpBranch %M_done
%M_done = OpLabel
)";
    const auto prefix="%ef_mask"+std::to_string(group)+"_";
    for (auto block:{&constants,&commands}) {
        for (size_t i=0;(i=block->find("%M_",i))!=block->npos;i+=prefix.size())
            block->replace(i,3,prefix);
    }
    text.insert(globals,constants);
    text.insert(text.find("@zz_entry\n"),commands);
    return true;
}
} // namespace ef
