#include "fragment.h"

namespace ef {
namespace {
// UV0 repeats. Emission replaces RGB where the map has coverage. The
// game's alpha and all its other render targets remain unchanged.
constexpr auto constants=R"(
%i0 = OpConstant %zz_int 0
%zero = OpConstant %zz_float 0
%one = OpConstant %zz_float 1
%two = OpConstant %zz_float 2
%three = OpConstant %zz_float 3
%four = OpConstant %zz_float 4
%six = OpConstant %zz_float 6
%third = OpConstant %zz_float 0.333333333
%twothirds = OpConstant %zz_float 0.666666667
%epsilon = OpConstant %zz_float 0.00000001
%black = OpConstantComposite %zz_v3float %zero %zero %zero
%white = OpConstantComposite %zz_v3float %one %one %one
%center = OpConstantComposite %zz_v3float %three %three %three
%phase = OpConstantComposite %zz_v3float %zero %twothirds %third
)";

constexpr auto shade=R"(
%wrapped = OpExtInst %zz_v2float %zz_glsl Fract %uv
%map = OpLoad %zz_image2d_float %ef_glow_map
%extent = OpImageQuerySizeLod %zz_v2int %map %i0
%sizef = OpConvertSToF %zz_v2float %extent
%texel = OpFMul %zz_v2float %wrapped %sizef
%coords = OpConvertFToS %zz_v2int %texel
%pixel = OpImageFetch %zz_v4float %map %coords Lod %i0
%alpha = OpCompositeExtract %zz_float %pixel 3
%covered = OpFOrdGreaterThan %zz_bool %alpha %zero
OpSelectionMerge %done None
OpBranchConditional %covered %shade %done
%shade = OpLabel
%address = OpAccessChain %zz_ptr_Uniform_v4float %ef_glow_params %i0
%tint = OpLoad %zz_v4float %address
%dh = OpCompositeExtract %zz_float %tint 0
%ds = OpCompositeExtract %zz_float %tint 1
%dv = OpCompositeExtract %zz_float %tint 2
%gain = OpCompositeExtract %zz_float %tint 3
%r = OpCompositeExtract %zz_float %pixel 0
%g = OpCompositeExtract %zz_float %pixel 1
%b = OpCompositeExtract %zz_float %pixel 2
%highRG = OpExtInst %zz_float %zz_glsl FMax %r %g
%high = OpExtInst %zz_float %zz_glsl FMax %highRG %b
%lowRG = OpExtInst %zz_float %zz_glsl FMin %r %g
%low = OpExtInst %zz_float %zz_glsl FMin %lowRG %b
%chroma = OpFSub %zz_float %high %low
%divisor = OpExtInst %zz_float %zz_glsl FMax %chroma %epsilon
%red = OpFOrdEqual %zz_bool %high %r
%green = OpFOrdEqual %zz_bool %high %g
%gb = OpFSub %zz_float %g %b
%br = OpFSub %zz_float %b %r
%rg = OpFSub %zz_float %r %g
%other = OpSelect %zz_float %green %br %rg
%delta = OpSelect %zz_float %red %gb %other
%pair = OpSelect %zz_float %green %two %four
%sector = OpSelect %zz_float %red %zero %pair
%fraction = OpFDiv %zz_float %delta %divisor
%sextant = OpFAdd %zz_float %sector %fraction
%hue = OpFDiv %zz_float %sextant %six
%shifted = OpFAdd %zz_float %hue %dh
%h3 = OpCompositeConstruct %zz_v3float %shifted %shifted %shifted
%angles = OpFAdd %zz_v3float %h3 %phase
%cycle = OpExtInst %zz_v3float %zz_glsl Fract %angles
%scaled = OpVectorTimesScalar %zz_v3float %cycle %six
%signed = OpFSub %zz_v3float %scaled %center
%peak = OpExtInst %zz_v3float %zz_glsl FAbs %signed
%wave = OpFSub %zz_v3float %peak %white
%pure = OpExtInst %zz_v3float %zz_glsl FClamp %wave %black %white
%safeValue = OpExtInst %zz_float %zz_glsl FMax %high %epsilon
%s0 = OpFDiv %zz_float %chroma %safeValue
%s1 = OpFAdd %zz_float %s0 %ds
%sat = OpExtInst %zz_float %zz_glsl FClamp %s1 %zero %one
%v1 = OpFAdd %zz_float %high %dv
%value = OpExtInst %zz_float %zz_glsl FClamp %v1 %zero %one
%difference = OpFSub %zz_v3float %pure %white
%weighted = OpVectorTimesScalar %zz_v3float %difference %sat
%rgb = OpFAdd %zz_v3float %white %weighted
%power = OpFMul %zz_float %gain %alpha
%level = OpFMul %zz_float %power %value
%lit = OpVectorTimesScalar %zz_v3float %rgb %level
%original = OpLoad %zz_v4float %zz_out_loc0
%result = OpVectorShuffle %zz_v4float %lit %original 0 1 2 6
OpStore %zz_out_loc0 %result
OpBranch %done
%done = OpLabel
OpReturn
OpFunctionEnd
)";

Patched add_emission(std::string &text) {
    if (text.find("%zz_out_loc0 = OpVariable %zz_ptr_Output_v4float Output")==text.npos) return {};
    const bool two=text.find("%zz_in_loc0 = OpVariable %zz_ptr_Input_v2float Input")!=text.npos;
    if (!two && text.find("%zz_in_loc0 = OpVariable %zz_ptr_Input_v4float Input")==text.npos) return {};
    constexpr std::string_view globals="@zz_globals\n";
    const auto marker=text.find(globals);
    if (marker==text.npos) return {};
    text.replace(marker,globals.size(),constants);
    const auto start=text.find("%zz_main = OpFunction %zz_void ");
    if (start==text.npos) return {};
    const auto end=text.find('\n',start);
    const auto type=text.rfind(' ',end)+1;
    auto signature=text.substr(type,end-type);
    // Call a separate function at each normal return in the entry point.
    // Early discards and returns inside the game's helper functions stay intact.
    auto limit=text.find("OpFunctionEnd",end);
    if (limit==text.npos) return {};
    u32 count=0;
    for (auto pos=text.find("\nOpReturn\n",end);pos<limit;pos=text.find("\nOpReturn\n",pos+1)) {
        auto call="%emit"+std::to_string(++count)+" = OpFunctionCall %zz_void %emission\n";
        text.insert(pos+1,call);
        pos+=call.size();
        limit+=call.size();
    }
    if (!count) return {};
    text+="\n%emission = OpFunction %zz_void None "+signature+"\n%start = OpLabel\n";
    if (two) text+="%uv = OpLoad %zz_v2float %zz_in_loc0\n";
    else text+="%uv4 = OpLoad %zz_v4float %zz_in_loc0\n%uv = OpVectorShuffle %zz_v2float %uv4 %uv4 0 1\n";
    text+=shade;
    Patched result;
    result.matched=1;
    result.glow=true;
    return result;
}
}

Patched glow_fragment(std::span<const u32> words,u32 set,std::string &error) {
    return rewrite_fragment(words,set,FragmentMode::Glow,add_emission,error);
}
} // namespace ef
