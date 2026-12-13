#include "mask_fixture.h"
#include "script/scripts.h"
#include "shader/patch.h"
#include "shader/mask_patch.h"
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<error<<"\n";return 1;}} while(0)
int main() {
    std::string error;
    const std::filesystem::path root="mask-rule-case/Mods";
    std::filesystem::create_directories(root);
    constexpr u32 hash=0x12345678;
    mask_fixture::write(root,hash);
    std::ofstream(root/"coverage.dds",std::ios::binary)<<"fixture";
    Scripts vm;
    vm.load(root);
    CHECK(!vm.stats().invalid && !vm.stats().unsupportedRegex && vm.stats().maskRules==1);
    const auto &rules=vm.shader_rules();
    CHECK(rules.size()==1 && rules.front().mask);
    auto &mask=*rules[0].mask;
    CHECK(mask.parameter==191 && mask.lane==2 && mask.value==19.5f && mask.slot==83 &&
        !mask.location && mask.channel==3 && mask.threshold==.999f);
    for (u32 i=41;i<=43;++i) {
        auto draw=vm.execute({hash,3,30,1,i});
        CHECK(!draw.failed && draw.draws.size()==1 && draw.draws[0].maskRule==(i==41?1u:0u));
    }
    auto compile=[&](std::string code) {
        return compile_hlsl(code,VK_SHADER_STAGE_FRAGMENT_BIT,error,false);
    };
    for (auto dim:{"2","4"}) {
        auto code=compile(std::string("float4 main(float")+dim+" uv:TEXCOORD0):SV_Target{return uv.xyxy;}");
        auto io=reflect(code);
        CHECK(mask_matches(code,io,rules[0]));
        auto result=patch_fragment(code,io,2,rules,error);
        CHECK(result.mask && result.matched==1 && !result.words.empty());
        auto after=reflect(result.words);
        CHECK(after.inputFormat==io.inputFormat && after.outputFormat==io.outputFormat);
        CHECK(after.cb.size()==1 && after.cb[0].size==257*16 && after.t.size()==3);
        auto copy=rules;
        copy[0].pattern="(?<header>dcl_input_ps linear v1\\.xy\\n)";
        CHECK(mask_matches(code,io,copy[0])==(std::string_view(dim)=="2"));
    }
    auto alt=compile("float4 main(float3 x:TEXCOORD0):SV_Target{return x.xyzz;}");
    CHECK(!mask_matches(alt,reflect(alt),rules[0]));
    auto early=compile("[earlydepthstencil] float4 main(float2 uv:TEXCOORD0):SV_Target{return uv.xyxy;}");
    CHECK(!early.empty() && !mask_matches(early,reflect(early),rules[0]));
    auto invalid=[&](std::string what,std::string to) {
        std::string text=mask_fixture::rule;
        text.replace(text.find(what),what.size(),to);
        std::ofstream(root/"coverage.ini")<<text;
        vm.load(root);
        return !vm.stats().maskRules && vm.stats().unsupportedRegex==1 && vm.shader_rules().empty() &&
            vm.shader_issues().size()==1 && vm.shader_issues().front().reason=="DXBC replacement";
    };
    CHECK(invalid("discard_nz","discard_z"));
    CHECK(invalid("l(191, 0)","l(256, 0)"));
    CHECK(invalid("v1.xyxx","v0.xyxx"));
    CHECK(invalid("ftou","ftoi"));
    CHECK(invalid("t83.xyzw","t84.xyzw"));
    CHECK(invalid("0.999","nan"));
}
