#include "shader/predicates.h"
#include "script/scripts.h"
#include "vulkan/ttl/sequence.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
int main() {
    const auto mods=std::filesystem::path("lod-copy-case/Mods");
    std::filesystem::create_directories(mods);
    std::ofstream(mods/"patterns.ini")<<R"ini([ShaderRegexMultiply]
shader_model=vs_5_0
filter_index=123
[ShaderRegexMultiply.Pattern]
\n\h*mul(?:_sat)?\hr\d+\.[xyzw],\hr\d+\.[xyzw],\hl\(4\.58366\d*\)\n
[ShaderRegexLod]
shader_model=ps_5_0
filter_index=321
[ShaderRegexLod.Pattern]
^ps_5_0\n(?:dcl_globalFlags[^\n]*\n)?dcl_constantbuffer CB0\[\d+\], immediateIndexed\ndcl_sampler s0, mode_default\ndcl_resource_texture2d \(float,float,float,float\) t0\ndcl_input_ps linear v1\.xy\ndcl_output o0\.xyzw\nsample_l_indexable\(texture2d\)\(float,float,float,float\) o0\.xyzw, v1\.xyxx, t0\.xyzw, s0, cb0\[\d+\]\.[xyzw]\nret\b
)ini";
    Scripts vm;
    vm.load(mods);
    const auto &rules=vm.shader_predicates();
    CHECK(rules.size()==2 && !vm.stats().unsupportedRegex);
    auto compile=[](std::string source,VkShaderStageFlagBits stage) {
        std::string error;
        auto words=compile_hlsl(source,stage,error);
        if (words.empty()) throw std::runtime_error(error);
        return reflect(words);
    };
    auto vertex=[&](std::string expr) {
        return compile("float4 main(float x:POSITION):SV_Position{return float4("+expr+",x,x,1);}",VK_SHADER_STAGE_VERTEX_BIT);
    };
    auto pixel=[&](std::string expr) {
        return compile("Texture2D<float4> t : register(t0); SamplerState s : register(s0);"
                       "cbuffer B:register(b0){float4 b;}; float4 main(float2 uv:TEXCOORD0):SV_Target{return "+expr+";}",
                       VK_SHADER_STAGE_FRAGMENT_BIT);
    };
    auto vs=vertex("saturate(x*4.583663)");
    auto ps=pixel("t.SampleLevel(s,uv,b.y)");
    CHECK(ps.lodCopy && vs.scalarProducts.size()==1);
    auto out=match_declarations(vs,ps,rules);
    CHECK(out.vertex==123 && out.pixel==321);
    CHECK(!match_declarations(vertex("x*4.583674"),{},rules).vertex);
    CHECK(!match_declarations(vertex("x+4.583663"),{},rules).vertex);
    CHECK(!pixel("t.SampleLevel(s,uv,b.y)*2").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv.yx,b.y)").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv,0)").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv,b.y+1)").lodCopy);
    CHECK(!pixel("t.Sample(s,uv)").lodCopy);
    CHECK(!pixel("t.SampleLevel(s,uv,b.y).zyxw").lodCopy);
    ttl::Sequence event;
    const ttl::Image scene{1,0,0,1920,1080,26},depth{2,0,0,1920,1080,40},copy{3,0,0,1920,1080,41};
    CHECK(!event.finish(12,depth,copy));
    CHECK(event.begin(12,scene,depth) && event.begin(12,scene,depth));
    auto impostor=depth;
    ++impostor.serial;
    CHECK(!event.finish(12,impostor,copy));
    impostor=depth;impostor.layer=1;
    CHECK(!event.finish(12,impostor,copy));
    impostor=copy;impostor.width=1280;
    CHECK(!event.finish(12,depth,impostor));
    CHECK(!event.finish(13,depth,copy));
    CHECK(event.finish(12,depth,copy) && !event.finish(12,depth,copy));
    CHECK(!event.begin(13,scene,copy));
}
