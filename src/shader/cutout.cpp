#include "fragment.h"

namespace ef {
// Placing the kill in a helper keeps the caller's structured control
// flow and OpPhi predecessors intact. Run before the game's first access.
bool add_cutout(std::string &text) {
    const bool two=text.find("%zz_in_loc0 = OpVariable %zz_ptr_Input_v2float Input")!=text.npos;
    if (!two && text.find("%zz_in_loc0 = OpVariable %zz_ptr_Input_v4float Input")==text.npos) return false;
    // Discard after forced early tests cannot undo depth/stencil writes.
    if (text.find("OpExecutionMode %zz_main EarlyFragmentTests")!=text.npos) return false;
    auto globals=text.find("@zz_globals\n");
    if (globals==text.npos) return false;
    text.insert(globals,"%cut_lod = OpConstant %zz_int 0\n%cut_full = OpConstant %zz_float 1\n");
    const auto entry=text.find("%zz_main = OpFunction %zz_void ");
    if (entry==text.npos) return false;
    const auto end=text.find('\n',entry);
    const auto type=text.rfind(' ',end)+1;
    auto signature=text.substr(type,end-type);
    auto first=text.find(" = OpLabel\n",end);
    if (first==text.npos) return false;
    first=text.find('\n',first)+1;
    while (first<text.size()) {
        const auto next=text.find('\n',first);
        auto line=std::string_view(text).substr(first,next-first);
        if (line.find(" = OpVariable ")==line.npos && !line.starts_with("OpLine ") && line!="OpNoLine") break;
        if (next==text.npos) return false;
        first=next+1;
    }
    text.insert(first,"%cut_call = OpFunctionCall %zz_void %cut_test\n");
    text+="\n%cut_test = OpFunction %zz_void None "+signature+"\n%cut_entry = OpLabel\n";
    if (two) text+="%cut_uv = OpLoad %zz_v2float %zz_in_loc0\n";
    else text+="%cut_uv4 = OpLoad %zz_v4float %zz_in_loc0\n%cut_uv = OpVectorShuffle %zz_v2float %cut_uv4 %cut_uv4 0 1\n";
    text+=R"(
%cut_map = OpLoad %zz_image2d_float %ef_cutout_map
%cut_size = OpImageQuerySizeLod %zz_v2int %cut_map %cut_lod
%cut_extent = OpConvertSToF %zz_v2float %cut_size
%cut_wrap = OpExtInst %zz_v2float %zz_glsl Fract %cut_uv
%cut_xy = OpFMul %zz_v2float %cut_extent %cut_wrap
%cut_coord = OpConvertFToS %zz_v2int %cut_xy
%cut_texel = OpImageFetch %zz_v4float %cut_map %cut_coord Lod %cut_lod
%cut_alpha = OpCompositeExtract %zz_float %cut_texel 3
%cut_hidden = OpFOrdLessThan %zz_bool %cut_alpha %cut_full
OpSelectionMerge %cut_end None
OpBranchConditional %cut_hidden %cut_discard %cut_end
%cut_discard = OpLabel
OpKill
%cut_end = OpLabel
OpReturn
OpFunctionEnd
)";
    return true;
}
} // namespace ef
