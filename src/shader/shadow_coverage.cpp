#include "fragment.h"

namespace ef {
// Reuse the material block and two sampled images. The first image supplies
// opacity, the second still supplies the independent cutout. Run before the
// first divergent branch so mask derivatives cover the entire fragment quad.
void add_shadow_coverage(MaterialCode &code) {
    code.globals+=R"(
%sh_one = OpConstant %zz_int 1
%sh_step = OpConstantComposite %zz_v2int %sh_one %sh_one
%sh_half = OpConstant %zz_float 0.5
%sh_center = OpConstantComposite %zz_v2float %sh_half %sh_half
%sh_ax = OpConstant %zz_float 0.067111
%sh_ay = OpConstant %zz_float 0.005837
%sh_axis = OpConstantComposite %zz_v2float %sh_ax %sh_ay
%sh_scale = OpConstant %zz_float 52.982918
)";
    code.functions+=R"(
%sh_block = OpAccessChain %zz_ptr_Uniform_v4float %ef_glow_params %cut_lod
%sh_p = OpLoad %zz_v4float %sh_block
%sh_a = OpCompositeExtract %zz_float %sh_p 0
%sh_c = OpCompositeExtract %zz_float %sh_p 1
%sh_channel = OpConvertFToU %zz_uint %sh_c
%sh_inv = OpCompositeExtract %zz_float %sh_p 2
%sh_inverse = OpFOrdGreaterThan %zz_bool %sh_inv %sh_half
%sh_flag = OpCompositeExtract %zz_float %sh_p 3
%sh_masked = OpFOrdGreaterThan %zz_bool %sh_flag %sh_half
%sh_map = OpLoad %zz_image2d_float %ef_glow_map
%sh_dim = OpImageQuerySizeLod %zz_v2int %sh_map %cut_lod
%sh_full = OpConvertSToF %zz_v2float %sh_dim
%sh_uv = OpFMul %zz_v2float %sh_full %cut_uv
%sh_dx = OpDPdx %zz_v2float %sh_uv
%sh_dy = OpDPdy %zz_v2float %sh_uv
%sh_x2 = OpDot %zz_float %sh_dx %sh_dx
%sh_y2 = OpDot %zz_float %sh_dy %sh_dy
%sh_sq = OpExtInst %zz_float %zz_glsl FMax %sh_x2 %sh_y2
%sh_rate = OpExtInst %zz_float %zz_glsl FMax %sh_sq %cut_full
%sh_log = OpExtInst %zz_float %zz_glsl Log2 %sh_rate
%sh_level = OpFMul %zz_float %sh_log %sh_half
%sh_i = OpConvertFToS %zz_int %sh_level
%sh_n = OpImageQueryLevels %zz_int %sh_map
%sh_last = OpISub %zz_int %sh_n %sh_one
%sh_mip = OpExtInst %zz_int %zz_glsl SMin %sh_last %sh_i
%sh_size = OpImageQuerySizeLod %zz_v2int %sh_map %sh_mip
%sh_extent = OpConvertSToF %zz_v2float %sh_size
%sh_xy = OpFMul %zz_v2float %sh_extent %cut_wrap
%sh_at = OpFSub %zz_v2float %sh_xy %sh_center
%sh_floor = OpExtInst %zz_v2float %zz_glsl Floor %sh_at
%sh_frac = OpFSub %zz_v2float %sh_at %sh_floor
%sh_x = OpCompositeExtract %zz_float %sh_frac 0
%sh_y = OpCompositeExtract %zz_float %sh_frac 1
%sh_base = OpConvertFToS %zz_v2int %sh_floor
%sh_next = OpIAdd %zz_v2int %sh_base %sh_step
%sh_lo = OpSMod %zz_v2int %sh_base %sh_size
%sh_hi = OpSMod %zz_v2int %sh_next %sh_size
%sh_10 = OpVectorShuffle %zz_v2int %sh_hi %sh_lo 0 3
%sh_01 = OpVectorShuffle %zz_v2int %sh_lo %sh_hi 0 3
%sh_t00 = OpImageFetch %zz_v4float %sh_map %sh_lo Lod %sh_mip
%sh_t10 = OpImageFetch %zz_v4float %sh_map %sh_10 Lod %sh_mip
%sh_t01 = OpImageFetch %zz_v4float %sh_map %sh_01 Lod %sh_mip
%sh_t11 = OpImageFetch %zz_v4float %sh_map %sh_hi Lod %sh_mip
%sh_v00 = OpVectorExtractDynamic %zz_float %sh_t00 %sh_channel
%sh_v10 = OpVectorExtractDynamic %zz_float %sh_t10 %sh_channel
%sh_v01 = OpVectorExtractDynamic %zz_float %sh_t01 %sh_channel
%sh_v11 = OpVectorExtractDynamic %zz_float %sh_t11 %sh_channel
%sh_top = OpExtInst %zz_float %zz_glsl FMix %sh_v00 %sh_v10 %sh_x
%sh_bottom = OpExtInst %zz_float %zz_glsl FMix %sh_v01 %sh_v11 %sh_x
%sh_value = OpExtInst %zz_float %zz_glsl FMix %sh_top %sh_bottom %sh_y
%sh_rev = OpFSub %zz_float %cut_full %sh_value
%sh_mask = OpSelect %zz_float %sh_inverse %sh_rev %sh_value
%sh_cover = OpSelect %zz_float %sh_masked %sh_mask %cut_full
%sh_alpha = OpFMul %zz_float %sh_cover %sh_a
%sh_frag = OpLoad %zz_v4float %shadow_position
%sh_pos = OpVectorShuffle %zz_v2float %sh_frag %sh_frag 0 1
%sh_pixel = OpExtInst %zz_v2float %zz_glsl Floor %sh_pos
%sh_seed = OpDot %zz_float %sh_pixel %sh_axis
%sh_inner = OpExtInst %zz_float %zz_glsl Fract %sh_seed
%sh_product = OpFMul %zz_float %sh_inner %sh_scale
%sh_noise = OpExtInst %zz_float %zz_glsl Fract %sh_product
%sh_hidden = OpFOrdLessThanEqual %zz_bool %sh_alpha %sh_noise
%shadow_hidden = OpLogicalOr %zz_bool %cut_hidden %sh_hidden
)";
}
} // namespace ef
