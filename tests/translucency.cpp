#include "script/scripts.h"
#include "shader/predicates.h"
#include <fstream>
#include <iostream>
using namespace ef;
#define CHECK(v) do {if (!(v)){std::cerr<<"Failed line "<<__LINE__<<": " #v "\n";return 1;}}while(0)

int main() {
    namespace fs=std::filesystem;
    const auto mods=fs::path("transparent-case/Mods");
    fs::create_directories(mods);
    // Position may precede or follow the numbered varyings in DXBC.
    const std::string prefix=R"rx(^vs_5_0\n(?:dcl_globalFlags[^\n]*\n)?(?:dcl_constantbuffer[^\n]*\n)+dcl_resource_structured t\d+, \d+\n(?:dcl_(?:resource|sampler)[^\n]*\n)*(?:dcl_input v\d+\.[xyzw]+\n)+dcl_input_sgv v\d+\.x, instance_id\n)rx";
    std::ofstream(mods/"input.ini")<<R"([ShaderRegexFirst]
shader_model=vs_5_0
filter_index=20
[ShaderRegexFirst.Pattern]
)"<<prefix<<R"(dcl_output_siv o0\.xyzw, position\ndcl_output o1\.xy\ndcl_output o2\.x\n
[ShaderRegexLast]
shader_model=vs_5_0
$lit=1
post $lit=0
[ShaderRegexLast.Pattern]
)"<<prefix<<R"(dcl_output o0\.xy\ndcl_output o1\.x\ndcl_output_siv o2\.xyzw, position\n
[ShaderRegexHole]
shader_model=vs_5_0
filter_index=88
[ShaderRegexHole.Pattern]
)"<<prefix<<R"(dcl_output o0\.xy\ndcl_output_siv o2\.xyzw, position\n
[TextureOverrideModel]
hash=11112222
handling=skip
if $lit
    run=CommandList\EFMITTL\Draw
endif
)";
    auto library=[&](std::string version) {
        std::ofstream(mods/"ttl.ini")<<"namespace=EFMITTL\n[Constants]\nglobal locked $version="<<version<<R"(
global $fallback=0
global $count=27
global $first=12
global $alpha=0.5
global $mask_channel=3
global $mask_invert=1
global $vs_kind=1
global $forward_seen=1
global $lit_seen=1
global $copy_after_lit=0
[ShaderRegexEFMITTLDepthCopy]
shader_model=ps_5_0
post run=CommandListComposite
[ShaderRegexEFMITTLDepthCopy.Pattern]
sample_l_indexable
[Present]
post run=CommandListFrameReset
[CommandListFrameReset]
if $forward_seen
  if $lit_seen && $copy_after_lit
    $fallback=0
  else
    $fallback=1
  endif
endif
[CommandListDraw]
if first_instance == 0
    if $fallback
        run=CommandListDrawOpaque
    endif
endif
[CommandListDrawOpaque]
drawindexed = $count, $first, 0
)";
    };
    library("0.57");
    Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().opaqueTranslucency && !vm.stats().errors && !vm.stats().invalid);
    CHECK(vm.stats().shaderPredicates==2 && vm.stats().unsupportedRegex==2);
    std::string error;
    const auto code=compile_hlsl(R"(
        struct Output {float4 p:SV_Position;float2 uv:TEXCOORD0;float mask:TEXCOORD1;};
        StructuredBuffer<float4> bones : register(t0);
        cbuffer Params : register(b0) {float4 offset;};
        Output main(float2 uv:TEXCOORD0,uint i:SV_InstanceID) {
            Output o; o.uv=uv; o.p=bones[i]+offset; o.mask=o.p.z; return o;
        }
    )",VK_SHADER_STAGE_VERTEX_BIT,error);
    CHECK(!code.empty());
    auto vs=reflect(code);
    CHECK(vs.instanceIndex && vs.position && !vs.complexIO);
    const auto &rules=vm.shader_predicates();
    auto matched=match_declarations(vs,{},rules);
    CHECK(matched.vertex==20.f && matched.commands.size()==1);
    auto rejects=[&](Interface bad) {
        auto result=match_declarations(bad,{},rules);
        return !result.vertex && result.commands.empty();
    };
    auto bad=vs;bad.instanceIndex=false;CHECK(rejects(bad));
    bad=vs;bad.t.front().readOnly=false;CHECK(rejects(bad));
    bad=vs;bad.outputFormat[2]=VK_FORMAT_R32_SFLOAT;CHECK(rejects(bad));
    bad=vs;bad.outputFormat[1]=VK_FORMAT_R32G32_SFLOAT;CHECK(rejects(bad));
    Input input{0x11112222,96};
    input.outputs=3;input.depth=true;
    input.shaderCommands=matched.commands;
    for (int i=0;i<2;++i) {
        auto out=vm.execute(input);
        CHECK(out.skip && !out.failed && out.draws.size()==1);
        CHECK(out.draws[0].draw.count==27 && out.draws[0].draw.first==12);
        auto opacity=out.draws[0].opacity;
        CHECK(opacity && opacity->lit && opacity->alpha==.5f && opacity->channel==3 && opacity->invert);
        vm.present();
    }
    input.start=1;
    CHECK(vm.execute(input).draws.empty());
    library("0.58");
    vm.load(mods);
    CHECK(!vm.stats().opaqueTranslucency && vm.value("$\\efmittl\\fallback")==0);
}
