#include "shader/predicates.h"
#include "shader/graphics.h"
#include "script/scripts.h"
#include <d3dcompiler.h>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": "<<#x "\n";return 1;}}while(0)
namespace {
constexpr char program[]=R"(Texture2D<int4> Signed : register(t0);
Texture2D<uint4> Unsigned : register(t1);
Texture3D<float4> Volume : register(t2);
Texture2DArray<float4> Layers : register(t3);
TextureCube<float4> Cube : register(t4);
Texture1D<float4> Ramp : register(t5);
Buffer<float4> Values : register(t6);
SamplerState s : register(s0);
struct V {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation uint4 id : TEXCOORD1;
    noperspective float3 axis : TEXCOORD2;
    centroid float4 tint : TEXCOORD3;
    sample float2 jitter : TEXCOORD4;
};
float4 main(V i) : SV_Target {
    int3 a=int3(i.position.xy,0);
    float4 c=float4(Signed.Load(a))+float4(Unsigned.Load(a));
    c+=Volume.SampleLevel(s,i.axis,0);
    c+=Layers.SampleLevel(s,float3(i.uv,i.id.x),0);
    c+=Cube.SampleLevel(s,i.axis,0);
    c+=Ramp.SampleLevel(s,i.jitter.x,0);
    return c*i.tint+Values[i.id.y];
})";

std::string reference() {
    ID3DBlob *code{},*assembly{};
    if (FAILED(D3DCompile(program,sizeof(program)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)))
        return {};
    auto result=D3DDisassemble(code->GetBufferPointer(),code->GetBufferSize(),0,nullptr,&assembly);
    code->Release();
    if (FAILED(result)) return {};
    std::istringstream in(static_cast<const char *>(assembly->GetBufferPointer()));
    assembly->Release();
    std::string out;
    for (std::string line;std::getline(in,line);)
        if (line.starts_with("dcl_resource_") || line.starts_with("dcl_input_ps") || line.starts_with("dcl_output "))
            out+=line+"\n";
    return out;
}
}

int main() {
    auto compile=[](std::string_view text) {
        std::string error;
        auto words=compile_hlsl(text,VK_SHADER_STAGE_FRAGMENT_BIT,error);
        if (words.empty()) throw std::runtime_error(error);
        return words;
    };
    auto words=compile(program);
    auto ps=reflect(words);
    const auto actual=shader_declarations(ps,true,words),expected=reference();
    std::cout<<actual;
    if (expected.empty() || actual!="ps_5_0\n"+expected) {
        std::cerr<<"Expected:\n"<<expected;return 1;
    }
    constexpr u32 dims[]{D3D_SRV_DIMENSION_TEXTURE2D,D3D_SRV_DIMENSION_TEXTURE2D,D3D_SRV_DIMENSION_TEXTURE3D,
        D3D_SRV_DIMENSION_TEXTURE2DARRAY,D3D_SRV_DIMENSION_TEXTURECUBE,D3D_SRV_DIMENSION_TEXTURE1D,D3D_SRV_DIMENSION_BUFFER};
    CHECK(ps.t.size()==std::size(dims) && ps.t[0].sintImage && ps.t[1].uintImage);
    CHECK(!ps.t[0].float2D() && !ps.t[1].float2D());
    for (u32 i=0;i<ps.t.size();++i) CHECK(ps.t[i].dimension()==dims[i]);

    GraphicsSource replacement{words,ps};
    std::vector<u32> linked;u32 extras{};
    CHECK(link_graphics(replacement,ps,0,linked,extras));
    auto mismatch=ps;
    mismatch.t[0].sintImage=false;
    CHECK(!link_graphics(replacement,mismatch,0,linked,extras));
    mismatch=ps;mismatch.t[2].imageKind=Register::Cube;
    CHECK(!link_graphics(replacement,mismatch,0,linked,extras));

    const auto mods=std::filesystem::path("declarations-case/Mods");
    std::filesystem::create_directories(mods);
    std::ofstream(mods/"test.ini")<<R"ini(namespace=Declarations
[ShaderRegexWrongType]
shader_model=ps_5_0
filter_index=12
[ShaderRegexWrongType.Pattern]
dcl_resource_texture2d \(float,float,float,float\) t0\n
[ShaderRegexWrongInterpolation]
shader_model=ps_5_0
filter_index=14
[ShaderRegexWrongInterpolation.Pattern]
dcl_input_ps linear v4\.xyzw\n
[ShaderRegexMatch]
shader_model=ps_5_0
filter_index=17
[ShaderRegexMatch.Pattern]
dcl_resource_texture2d \(sint,sint,sint,sint\) t0\n
[ShaderRegexMatch.Pattern2]
dcl_input_ps constant v2\.xy\ndcl_input_ps linear noperspective v3\.xyz\ndcl_input_ps linear centroid v4\.xyzw\ndcl_input_ps linear sample v5\.x\n
[Constants]
global $ranges=0
global $empty=0
global $metadata=0
[TextureOverrideProbe]
hash=1234abcd
match_index_count=3
ps-t1=null
$ranges=ps->srv_slot_count*10000+ps->srv_first_slot*100+ps->srv_last_slot
$empty=(vs->srv_first_slot == -1) && (vs->srv_last_slot == -1) && (vs->srv_slot_count == 0) && (vs->srv_dimension(0) == -1) && (vs->cb_size(0) == -1)
$metadata=(ps->cb_slot_count == 2) && (ps->cb_first_slot == 2) && (ps->cb_last_slot == 5) && (ps->srv_type(0) == 0) && (ps->srv_stride(0) == -1) && (ps->srv_dimension(3) == 8) && (ps->cb_size(2) == 32)
)ini";
    Scripts vm;vm.load(mods);
    const auto &rules=vm.shader_predicates();
    CHECK(rules.size()==3 && !vm.stats().unsupportedRegex && !vm.stats().invalid);
    CHECK(match_declarations({},ps,rules,{},{},words).pixel==17);
    CHECK(!match_declarations({},ps,rules).pixel);
    auto changed=std::string(program);
    changed.replace(changed.find("centroid float4"),8,"linear");
    auto other=compile(changed);
    CHECK(match_declarations({},reflect(other),rules,{},{},other).pixel==14);

    // Declaration ranges do not change when a script unbinds t1. Only
    // declared slots count, including holes and an unbound volume.
    Input in{0x1234abcd,3};
    in.vertex.declared=in.pixel.declared=true;
    in.pixel.cbType[2]=1;in.pixel.cbType[5]=2;in.psSize[2]=32;
    in.pixel.type[1]=in.pixel.type[3]=in.pixel.type[9]=1;
    in.pixel.dimension[3]=ps.t[2].dimension();
    auto result=vm.execute(in);
    CHECK(result.matched && !result.failed && !vm.stats().errors);
    CHECK(vm.value("$\\declarations\\ranges")==30109);
    CHECK(vm.value("$\\declarations\\empty")==1);
    CHECK(vm.value("$\\declarations\\metadata")==1);
    std::cout<<"DXBC and SPIR-V declarations match. Slot ranges and missing fields passed.\n";
}
