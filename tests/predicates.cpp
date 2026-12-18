#include "script/scripts.h"
#include "shader/predicates.h"
#include <fstream>
#include <iostream>

#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)
using namespace ef;
int main() {
    const auto root=std::filesystem::path("predicate-case/Mods");
    std::filesystem::create_directories(root);
    std::ofstream(root/"mods.ini")<<R"(namespace=Predicate
[Constants]
global $order = 0
global $ok = 0
[ShaderRegexZPixel]
shader_model=ps_5_0
filter_index=83
$order=$order*10+3
post $order=$order*10+6
[ShaderRegexZPixel.Pattern]
dcl_output o1\.xyzw\n
[ShaderRegexPre]
shader_model=vs_5_0
filter_index=17
$order=$order*10+1
post $order=$order*10+4
[ShaderRegexAPixel]
shader_model=ps_5_0
filter_index=82
$order=$order*10+2
post $order=$order*10+5
[ShaderRegexAPixel.Pattern]
dcl_resource_texture2d [^\n]* t0\n
[ShaderRegexAPixel.Pattern1]
dcl_output o0\.xyzw\n
[ShaderRegexReplacement]
shader_model=ps_5_0
$order=99
[ShaderRegexReplacement.Pattern]
dcl_output o0\.xyzw\n
[ShaderRegexReplacement.Pattern.Replace]
discard_z r0.x\n
[ShaderRegexBroken]
shader_model=ps_5_0
$order=100
[ShaderRegexBroken.Pattern]
(dcl_output
[ShaderRegexTexture]
shader_model=ps_5_0
$sample=10
[ShaderRegexTexture.Pattern]
\A(?:(?!\h*sample\w*\(texture2d\)\((?:float,?){4}\)\h[ro]\d+\.[xyzw]{3,4},\hv\d+\.\w+,\ht(?:\d|1\d|2[0-3])\.)[^\n]*\n)*?\h*sample\w*\(texture2d\)\((?:float,?){4}\)\h[ro]\d+\.[xyzw]{3,4},\hv\d+\.\w+,\ht0\.
[TextureOverrideTarget]
hash=12345678
match_index_count=100
if $order == 123 && vs == 17 && ps == 82
    $ok=1
    handling=skip
endif
)";
    Scripts vm;
    vm.load(root);
    CHECK(vm.stats().shaderPredicates==5 && vm.stats().unsupportedRegex==1);
    Interface vs{},ps{};
    vs.stage=VK_SHADER_STAGE_VERTEX_BIT;
    ps.stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    ps.t.push_back({0,8,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,0,0,false,true});
    ps.outputFormat[1]=VK_FORMAT_R32G32B32A32_SFLOAT;
    auto partial=match_declarations(vs,ps,vm.shader_predicates());
    CHECK(partial.commands.size()==2 && partial.pixel==83);
    ps.outputFormat[0]=VK_FORMAT_R32G32B32A32_SFLOAT;
    auto matched=match_declarations(vs,ps,vm.shader_predicates());
    CHECK(matched.commands.size()==3 && matched.vertex==17 && matched.pixel==82);
    Input draw{0x12345678,100};
    draw.shaderCommands=matched.commands;
    draw.vertexFilter=*matched.vertex;
    draw.pixelFilter=*matched.pixel;
    auto out=vm.execute(draw);
    CHECK(out.matched && out.skip && !out.failed && vm.value("$\\predicate\\ok")==1);
    CHECK(vm.value("$\\predicate\\order")==123456);
    CHECK(!vm.stats().errors);
    // A declaration hook can run independently. It still gets both phases
    // in vertex/pixel order when there is no readable geometry selector.
    vm.load(root);
    auto standalone=match_declarations(vs,ps,vm.pipeline_predicates());
    CHECK(standalone.commands.size()==3);
    Input unbound{};
    unbound.vertices=3;
    unbound.shaderCommands=standalone.commands;
    auto plain=vm.execute(unbound);
    CHECK(plain.matched && !plain.failed && !plain.skip && plain.draws.empty());
    CHECK(vm.value("$\\predicate\\order")==123456 && vm.value("$\\predicate\\ok")==0);
    std::string error;
    auto code=compile_hlsl(R"(
        Texture2D<float4> Image : register(t0);
        SamplerState S : register(s0);
        float4 main(float2 uv:TEXCOORD0):SV_Target {return Image.Sample(S,uv);}
    )",VK_SHADER_STAGE_FRAGMENT_BIT,error);
    CHECK(!code.empty());
    auto reflected=reflect(code);
    auto samples=direct_samples(code,reflected);
    CHECK(samples.size()==1 && samples[0].channels==4 && samples[0].slot==0);
    auto linked=match_declarations(vs,ps,vm.shader_predicates(),samples);
    CHECK(linked.commands.size()==4);
    samples.insert(samples.begin(),{3,1});
    CHECK(match_declarations(vs,ps,vm.shader_predicates(),samples).commands.size()==4);
    samples.front().channels=3;
    CHECK(match_declarations(vs,ps,vm.shader_predicates(),samples).commands.size()==3);
    samples.front().channels=0;
    CHECK(match_declarations(vs,ps,vm.shader_predicates(),samples).commands.size()==3);
    return 0;
}
