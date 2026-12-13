#include "shader/single_shadow.h"
#include "shader/predicates.h"
#include "script/scripts.h"
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)){std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<error<<"\n";return 1;}}while (0)
namespace {
constexpr const char *source=R"(
Texture2D<float4> tex:register(t7);
SamplerState nearest:register(s1);
cbuffer Material:register(b3) { float4 values; };
float4 main(float2 uv:TEXCOORD0):SV_Target0 {
    float4 value=tex.Sample(nearest,uv);
    if (CONDITION) discard;
    return values;
})";
auto fragment(const std::string &condition,std::string &error) {
    std::string code=source;
    code.replace(code.find("CONDITION"),9,condition);
    return compile_hlsl(code,VK_SHADER_STAGE_FRAGMENT_BIT,error,false);
}
constexpr auto mask=R"ini(
[ShaderRegexCoverage]
shader_model=ps_5_0
filter_index=712
temps=scope dim check
[ShaderRegexCoverage.Pattern]
(?<header>dcl_resource_texture2d.+\ndcl_output\ho0.xyzw\n)(?<discardmap>(?<discardmaphead>sample.+)t\d+(?<discardmaptail>.+\n))(?<body>.*discard_nz.*\n)(?<output>mov.*\n)
[ShaderRegexCoverage.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
dcl_resource_texture2d (float,float,float,float) t85
[ShaderRegexCoverage.Pattern.Replace]
${header}
ld_indexable(texture1d)(float,float,float,float) ${scope}.x, l(126, 0), t120.zzzz\n
ne ${scope}.x, ${scope}.x, l(0.000000)\n
resinfo_indexable(texture2d)(float,float,float,float) ${dim}.xyyy, l(0), t85.xyzw\n
and ${dim}.xyzw, ${dim}.xyzw, ${scope}.xxxx\n
add ${check}.x, ${dim}.x, ${dim}.y\n
if_nz ${check}.x\n
${discardmaphead}t85${discardmaptail}
else\n
${discardmap}
endif\n
${body}
${output}
[TextureOverrideCoverage]
hash=12345678
match_index_count=3
handling=skip
ps-t85=ref ResourceMask
z126=1
drawindexed=3,0,0
z126=0
drawindexed=3,3,0
[ResourceMask]
filename=test.dds
)ini";
}

int main() {
    std::string error;
    auto identify=[&](std::string condition) {
        auto words=fragment(condition,error);
        auto ps=reflect(words);
        return single_shadow(words,ps).role;
    };
    CHECK(identify("value.r < values.x")==SingleShadow::Discard);
    CHECK(identify("value.a * values.x < values.y")==SingleShadow::Diffuse);
    CHECK(identify("value.g < values.x")==SingleShadow::None);
    CHECK(identify("value.a < values.x")==SingleShadow::None);
    CHECK(identify("value.r < 0.5")==SingleShadow::None);
    CHECK(identify("value.r < values.x || value.a < values.y")==SingleShadow::None);
    auto words=fragment("value.r < values.x",error);
    auto ps=reflect(words);
    auto sample=single_shadow(words,ps);
    CHECK(sample.slot==0 && ps.t.front().binding!=0);
    auto multi=ps;multi.outputs=3;
    CHECK(single_shadow(words,multi).slot<0);
    const std::filesystem::path root="single-shadow-case/Mods";
    std::filesystem::create_directories(root);
    std::ofstream(root/"mask.ini")<<mask;
    std::ofstream(root/"test.dds",std::ios::binary)<<"fixture";
    Scripts vm;
    vm.load(root);
    CHECK(vm.stats().singleRules==1 && vm.stats().unsupportedRegex==0);
    CHECK(!match_declarations({},ps,vm.shader_predicates()).single);
    CHECK(!match_declarations({},ps,vm.shader_predicates(),{},{SingleShadow::Diffuse,0}).single);
    auto result=match_declarations({},ps,vm.shader_predicates(),{},sample);
    CHECK(result.pixel==712 && result.single && result.single->source==85 && result.shadowSlot==0);
    Input draw{0x12345678,3};
    draw.pixelViews=1;draw.outputs=1;draw.single=result.single;draw.discardSlot=result.shadowSlot;
    draw.pixelFilter=*result.pixel;
    auto out=vm.execute(draw);
    CHECK(out.skip && !out.failed && out.draws.size()==2);
    CHECK(out.draws[0].slots.get(DrawSlots::PixelViews,0).data && !out.draws[1].slots.get(DrawSlots::PixelViews,0).data);
    std::string bad=mask;
    bad.replace(bad.find("head}t85"),8,"head}t86");
    std::ofstream(root/"mask.ini")<<bad;
    vm.load(root);
    CHECK(!vm.stats().singleRules && vm.stats().unsupportedRegex==1 && vm.shader_predicates().empty());
}
