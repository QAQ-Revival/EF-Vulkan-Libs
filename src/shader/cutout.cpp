#include "fragment.h"

namespace ef {
// Placing the kill in a helper keeps the caller's structured control
// flow and OpPhi predecessors intact. Run before the game's first access.
void add_cutout(MaterialCode &code,bool two,bool shadow) {
    code.globals+="%cut_lod = OpConstant %zz_int 0\n%cut_full = OpConstant %zz_float 1\n";
    auto &text=code.functions;
    text+="\n%cut_test = OpFunction %zz_void None %signature\n%cut_entry = OpLabel\n";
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
)";
    if (shadow) add_shadow_coverage(code);
    text+="OpSelectionMerge %cut_end None\nOpBranchConditional ";
    text+=shadow?"%shadow_hidden":"%cut_hidden";
    text+=R"( %cut_discard %cut_end
%cut_discard = OpLabel
OpKill
%cut_end = OpLabel
OpReturn
OpFunctionEnd
)";
}
} // namespace ef
