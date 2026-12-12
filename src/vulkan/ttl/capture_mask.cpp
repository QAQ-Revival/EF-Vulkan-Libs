#include "capture.h"
#include "shader/shader.h"
#include <algorithm>
#include <spirv/unified1/spirv.h>
#include <spirv-tools/libspirv.hpp>

namespace ef::ttl {
namespace {
constexpr auto opacitySource=R"hlsl(
struct Params { float alpha; uint channel; uint invert; uint flags; };
[[vk::binding(0, EXTRA_SET)]] ConstantBuffer<Params> parameters;
[[vk::binding(1, EXTRA_SET)]] Texture2D<float4> opacityMap;
[[vk::binding(2, EXTRA_SET)]] Texture2D<float4> cutoutMap;

float maskAt(float2 uv) {
    uint w, h, levels;
    opacityMap.GetDimensions(0, w, h, levels);
    float2 dx = ddx(uv) * float2(w, h);
    float2 dy = ddy(uv) * float2(w, h);
    float rate = max(1.0, max(dot(dx, dx), dot(dy, dy)));
    uint mip = min(uint(floor(log2(rate) * 0.5)), levels - 1);
    opacityMap.GetDimensions(mip, w, h, levels);
    int2 extent = int2(w, h);
    float2 at = frac(uv) * float2(w, h) - 0.5;
    int2 base = int2(floor(at)) + extent;
    int2 lo = base % extent;
    int2 hi = (base + 1) % extent;
    float2 weight = frac(at);
    float4 a = lerp(opacityMap.Load(int3(lo, mip)), opacityMap.Load(int3(hi.x, lo.y, mip)), weight.x);
    float4 b = lerp(opacityMap.Load(int3(lo.x, hi.y, mip)), opacityMap.Load(int3(hi, mip)), weight.x);
    float v = lerp(a, b, weight.y)[min(parameters.channel, 3u)];
    return saturate(parameters.invert != 0 ? 1.0-v : v);
}

float4 main(UV_TYPE inputUV : TEXCOORD0) : SV_Target0 {
    float2 uv = inputUV.xy;
    float a = parameters.alpha < 0.0 ? 1.0 : parameters.alpha;
    if ((parameters.flags & 1u) != 0) a *= maskAt(uv);
    // Match the native RGB shader's point-loaded, repeating mip-0 alpha.
    // Keep the derivatives above the per-pixel discard. EQUAL alone cannot
    // reject a cutout fragment coincident with a different surviving triangle.
    if ((parameters.flags & 2u) != 0) {
        uint w, h;
        cutoutMap.GetDimensions(w, h);
        int2 xy = int2(frac(uv)*float2(w,h));
        if (cutoutMap.Load(int3(xy,0)).a < 1.0) discard;
    }
    return float4(0,0,0,saturate(a));
}
)hlsl";
}

bool MaskCode::compile(std::uint32_t extraSet,unsigned uvComponents,std::string &error) {
    words.clear();error.clear();
    if (uvComponents!=2 && uvComponents!=4) {error="Unsupported UV width";return false;}
    const auto source="#define EXTRA_SET "+std::to_string(extraSet)+"\n#define UV_TYPE float"+
                      std::to_string(uvComponents)+"\n"+opacitySource;
    auto module=compile_hlsl(source,VK_SHADER_STAGE_FRAGMENT_BIT,error);
    if (module.empty()) return false;
    // compile_hlsl reserves 0..31 for constant buffers. The extended
    // layout instead keeps opacity and native cutout in bindings 1 and 2.
    for (size_t p=5;p<module.size();p+=module[p]>>16) {
        if ((module[p]&65535)!=SpvOpDecorate || (module[p]>>16)!=4 ||
            module[p+2]!=SpvDecorationBinding) continue;
        if (module[p+3]==33 || module[p+3]==34) module[p+3]-=32;
    }
    if (!spvtools::SpirvTools(SPV_ENV_VULKAN_1_1).Validate(module)) {
        error="Invalid remapped opacity shader";return false;
    }
    const auto io=reflect(module);
    auto uv=uvComponents==2?VK_FORMAT_R32G32_SFLOAT:VK_FORMAT_R32G32B32A32_SFLOAT;
    if (io.inputFormat[0]!=uv || io.outputs!=1 || io.bindings.size()!=3) {
        error="Unexpected opacity interface";return false;
    }
    for (std::uint32_t index=0;index<3;++index) {
        if (!std::any_of(io.bindings.begin(),io.bindings.end(),[&](const Register &r) {
            return r.set==extraSet && r.binding==index && r.descriptors==1 && (index?
                r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && r.sampled2D && !r.uintImage:
                r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.size==sizeof(MaskParams));
        })) {
            error="Unexpected opacity binding "+std::to_string(index);return false;
        }
    }
    set=extraSet;words=std::move(module);
    return true;
}
}
