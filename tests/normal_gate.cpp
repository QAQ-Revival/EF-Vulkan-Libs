#include "shader/normal_gate.h"
#include "shader/predicates.h"
#include "script/scripts.h"
#include <spirv-tools/libspirv.hpp>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace ef;
#define CHECK(x) do {if (!(x)) throw std::runtime_error(#x);}while(0)
namespace {
const std::string shader=R"(
OpCapability Shader
%gl = OpExtInstImport "GLSL.std.450"
OpMemoryModel Logical GLSL450
OpEntryPoint Vertex %main "main" %color %position %flag
OpDecorate %color Location 4
OpDecorate %position BuiltIn Position
OpDecorate %flag Location 6
OpDecorate %material Block
OpMemberDecorate %material 0 Offset 208
OpDecorate %cb DescriptorSet 0
OpDecorate %cb Binding 3
%void = OpTypeVoid
%fn = OpTypeFunction %void
%bool = OpTypeBool
%i = OpTypeInt 32 0
%f = OpTypeFloat 32
%v2 = OpTypeVector %f 2
%v3 = OpTypeVector %f 3
%v4 = OpTypeVector %f 4
%pin = OpTypePointer Input %v2
%pout = OpTypePointer Output %v4
%pf = OpTypePointer Output %f
%material = OpTypeStruct %v4
%pblock = OpTypePointer Uniform %material
%ptr = OpTypePointer Uniform %f
%cb = OpVariable %pblock Uniform
%color = OpVariable %pin Input
%flag = OpVariable %pf Output
%position = OpVariable %pout Output
%i0 = OpConstant %i 0
%i1 = OpConstant %i 1
%zero = OpConstant %f 0
%half = OpConstant %f 0.5
%one = OpConstant %f 1
%fallback = OpConstantComposite %v3 %one %zero %zero
%main = OpFunction %void None %fn
%start = OpLabel
%xy = OpLoad %v2 %color
%addr = OpAccessChain %ptr %cb %i0 %i0
%value = OpLoad %f %addr
%condition = OpFOrdGreaterThan %bool %value %half
OpSelectionMerge %end None
OpBranchConditional %condition %yes %end
%yes = OpLabel
%x = OpCompositeExtract %f %xy 0
%y = OpCompositeExtract %f %xy 1
%dot = OpDot %f %xy %xy
%sat = OpExtInst %f %gl FClamp %dot %zero %one
%rest = OpFSub %f %one %sat
%z = OpExtInst %f %gl Sqrt %rest
%normal = OpCompositeConstruct %v3 %x %y %z
OpBranch %end
%end = OpLabel
%selected = OpPhi %v3 %fallback %start %normal %yes
%v = OpCompositeConstruct %v4 %selected %one
OpStore %position %v
OpStore %flag %value
OpReturn
OpFunctionEnd
)";
auto assemble(const std::string &text) {
    spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    std::vector<u32> result;
    CHECK(tools.Assemble(text,&result) && tools.Validate(result));
    return result;
}
Interface interface_for(const std::vector<u32> &words) {
    auto vs=reflect(words);
    CHECK(vs.cb.size()==1);
    auto block=vs.cb.front();
    vs.cb.resize(4);
    vs.cb[2].size=65536;vs.cb[2].indexed=true;
    vs.cb[3]=block;
    return vs;
}

constexpr auto rule=R"ini(namespace=Normal
[ShaderRegexSelect]
shader_model=vs_5_0
temps=toggle
[ShaderRegexSelect.Pattern]
(?ms)\A(?=.*^dcl_constantbuffer CB2\[4\d{3}\], dynamicIndexed\n)(?=.*^dcl_constantbuffer CB3\[14\], immediateIndexed\n)(?=.*^dcl_input (?P<color>v[45])\.xy\n)(?=.*^dcl_output_siv o0\.xyzw, position\n)(?=.*^dcl_output o7\.x\n)(?P<prefix>.*?^lt (?P<flag>r\d+)\.(?P<lane>[xyzw]), l\(0\.500000\), cb3\[13\]\.x\n)(?=dp2 .*\nsqrt .*\nmad (?P<normal>r\d+).*?(?P<base_normal>r\d+).*\nmovc .*\n)
[ShaderRegexSelect.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
[ShaderRegexSelect.Pattern.Replace]
${prefix}ld_indexable(texture1d)(float,float,float,float) ${toggle}.xyzw, l(162, 0, 0, 0), t120.xyzw\neq ${toggle}.y, ${toggle}.y, l(27.500000)\nor ${flag}.${lane}, ${flag}.${lane}, ${toggle}.y\n
[TextureOverridePair]
hash=12345678
match_index_count=3
handling=skip
y162=27.5
draw=from_caller
y162=0
draw=from_caller
)ini";
}

int main() {
    try {
        auto words=assemble(shader);
        auto vs=interface_for(words);
        auto edited=smooth_normal(words,vs);
        CHECK(edited.size()==words.size() && !edited.empty() && vs.cb[3].size==224);
        size_t changed=0;
        for (size_t i=0;i<words.size();++i) changed+=words[i]!=edited[i];
        CHECK(changed==2 && smooth_normal(edited,vs).empty());
        auto rejected=[&](std::string from,std::string to) {
            auto text=shader;
            text.replace(text.find(from),from.size(),to);
            auto other=assemble(text);
            return smooth_normal(other,interface_for(other)).empty();
        };
        CHECK(rejected("0.5","0.49"));
        CHECK(rejected("Location 4","Location 3"));
        CHECK(rejected("%cb %i0 %i0","%cb %i0 %i1"));
        CHECK(rejected("Sqrt %rest","Sqrt %dot"));
        CHECK(rejected("OpSelectionMerge","%used = OpLogicalNot %bool %condition\nOpSelectionMerge"));
        CHECK(rejected("%v = OpCompositeConstruct","%other = OpPhi %v3 %fallback %start %normal %yes\n%v = OpCompositeConstruct"));
        CHECK(rejected("%x = OpCompositeExtract","OpStore %flag %one\n%x = OpCompositeExtract"));
        const std::filesystem::path dir="normal-gate-case/Mods";
        std::filesystem::create_directories(dir);
        std::ofstream(dir/"normal.ini")<<rule;
        Scripts vm;
        vm.load(dir);
        CHECK(vm.stats().normalRules==1 && !vm.stats().unsupportedRegex && vm.stats().shaderPredicates==1);
        auto m=match_declarations(vs,{},vm.shader_predicates());
        CHECK(m.normalChecks.size()==1 && m.normalChecks[0].first==162*4+1);
        Input in{0x12345678,3};in.normalChecks=m.normalChecks;
        auto draw=vm.execute(in);
        CHECK(!draw.failed && draw.draws.size()==2 && draw.draws[0].smoothNormal && !draw.draws[1].smoothNormal);
        vs.cb[2].indexed=false;
        CHECK(match_declarations(vs,{},vm.shader_predicates()).normalChecks.empty());
    } catch (const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
