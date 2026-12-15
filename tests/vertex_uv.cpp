#include "shader/vertex_passthrough.h"
#include <spirv-tools/libspirv.hpp>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ef;
#define CHECK(x) do {if (!(x)) throw std::runtime_error(#x);} while (false)
constexpr auto source=R"hlsl(
cbuffer Transform : register(b0) {float4 translation;};
void main(float3 p:POSITION,float2 uv:TEXCOORD0,float3 n:NORMAL,float4 t:TANGENT,
#if EXTRA
    float2 secondary:TEXCOORD1,
#endif
    float2 smoothVec:TEXCOORD2,float4 previous:TEXCOORD4,
    out float4 pos:SV_Position,out float2 a:TEXCOORD0,
#if SPARSE
    [[vk::location(2)]] out float4 c:TEXCOORD2) {
#elif ORDERED
    out float3 b:TEXCOORD1,out float4 c:TEXCOORD2,
    [[vk::location(4)]] out float2 spare:TEXCOORD4) {
#else
#if EXTRA
    out float2 spare:TEXCOORD4,
#endif
    out float3 b:TEXCOORD1,out float4 c:TEXCOORD2) {
#endif
    pos=float4(p,1)+translation;
    a=uv+translation.xy;
#if EXTRA
#if OFFSET_UV
    spare=secondary+translation.xy;
#else
    spare=secondary;
#endif
#if LIVE_UV
    pos.x+=secondary.x;
#endif
#endif
#if SPARSE
    pos.xyz+=n*dot(smoothVec,smoothVec);
#elif NO_DOT
    b=n*(smoothVec.x+smoothVec.y);
#else
    b=n*dot(smoothVec,smoothVec);
#endif
    c=previous+t;
}
)hlsl";
GraphicsSource vertex(bool invert,const std::string &defines) {
    std::string error;
    auto words=compile_hlsl(defines+source,VK_SHADER_STAGE_VERTEX_BIT,error,invert);
    CHECK(!words.empty());
    auto io=reflect(words);
    return {std::move(words),std::move(io)};
}
void run(bool invert) {
    auto small=vertex(invert,"#define EXTRA 0\n");
    auto large=vertex(invert,"#define EXTRA 1\n");
    std::string error;
    auto ps=reflect(compile_hlsl("float4 main(float2 a:TEXCOORD0,float3 b:TEXCOORD1,float4 c:TEXCOORD2):SV_Target0{return float4(a,b.xy)+c;}",
                                 VK_SHADER_STAGE_FRAGMENT_BIT,error,false));
    auto &vs=small.reflection;
    CHECK(graphics_varyings(vs,ps) && !graphics_varyings(large.reflection,ps));
    VkVertexInputBindingDescription bindings[]={{0,40,VK_VERTEX_INPUT_RATE_VERTEX},{1,20,VK_VERTEX_INPUT_RATE_VERTEX},
                                               {2,16,VK_VERTEX_INPUT_RATE_VERTEX}};
    VkVertexInputAttributeDescription attrs[]={{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,1,VK_FORMAT_R16G16_SFLOAT,0},
        {2,0,VK_FORMAT_R32G32B32_SFLOAT,12},{3,0,VK_FORMAT_R32G32B32A32_SFLOAT,24},
        {4,1,VK_FORMAT_R16G16_SFLOAT,12},{5,2,VK_FORMAT_R32G32B32A32_SFLOAT,0}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.pVertexBindingDescriptions=bindings;input.vertexBindingDescriptionCount=std::size(bindings);
    input.pVertexAttributeDescriptions=attrs;input.vertexAttributeDescriptionCount=std::size(attrs);
    std::vector<u32> linked;
    u32 extras=0;
    auto mismatch=link_graphics(large,vs,2,linked,extras);
    CHECK(!mismatch && mismatch.slot==5 && mismatch.provided==VK_FORMAT_R32G32B32A32_SFLOAT &&
          mismatch.required==VK_FORMAT_R32G32_SFLOAT);
    CHECK(link_graphics(large,large.reflection,2,linked,extras));
    auto before=large.words;
    auto project=[&](const GraphicsSource &s){return project_vertex_uv(s,vs,ps,small.words,input);};
    CHECK(!project(small));
    auto result=project(large);
    CHECK(result && result->reflection.inputFormat==vs.inputFormat && result->reflection.outputFormat==vs.outputFormat);
    CHECK(link_graphics(*result,vs,2,linked,extras) && graphics_varyings(result->reflection,ps));
    CHECK(spvtools::SpirvTools(SPV_ENV_VULKAN_1_1).Validate(linked) && before==large.words);
    auto missing=vs;
    missing.cb.clear();
    CHECK(!link_graphics(*result,missing,2,linked,extras));
    CHECK(!project(vertex(invert,"#define EXTRA 1\n#define LIVE_UV 1\n")));
    CHECK(!project(vertex(invert,"#define EXTRA 1\n#define NO_DOT 1\n")));
    auto other=vertex(invert,"#define EXTRA 0\n#define NO_DOT 1\n");
    CHECK(!project_vertex_uv(large,other.reflection,ps,other.words,input));
    attrs[4].format=VK_FORMAT_R8G8B8A8_SNORM;
    CHECK(project(large));
    auto sparse=vertex(invert,"#define SPARSE 1\n");
    auto sparsePixel=ps;
    sparsePixel.inputFormat=sparse.reflection.outputFormat;
    CHECK(!sparsePixel.inputFormat[1] && sparsePixel.inputFormat[2]);
    auto reduced=project_vertex_uv(large,sparse.reflection,sparsePixel,sparse.words,input);
    CHECK(reduced && graphics_varyings(reduced->reflection,sparsePixel));
    CHECK(reduced->reflection.inputFormat==sparse.reflection.inputFormat);
    attrs[4].format=VK_FORMAT_R16G16_UINT;
    CHECK(!project(large));
    attrs[4].format=VK_FORMAT_R16G16_SFLOAT;
    std::swap(attrs[0],attrs[4]);
    CHECK(project(large));
    --input.vertexAttributeDescriptionCount;
    CHECK(!project(large));
    ++input.vertexAttributeDescriptionCount;
    ps.inputFormat[1]=VK_FORMAT_R32G32_SFLOAT;
    CHECK(!project(large));
    auto ordered=vertex(invert,"#define EXTRA 1\n#define ORDERED 1\n");
    auto &game=ordered.reflection;
    CHECK(game.outputFormat[4]==VK_FORMAT_R32G32_SFLOAT && !game.outputFormat[3]);
    auto pixel=ps;
    pixel.inputFormat=game.outputFormat;
    VkVertexInputAttributeDescription extended[]{
        {0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,1,VK_FORMAT_R32G32_SFLOAT,0},
        {2,0,VK_FORMAT_R32G32B32_SFLOAT,12},{3,0,VK_FORMAT_R32G32B32A32_SFLOAT,24},
        {4,1,VK_FORMAT_R16G16_SFLOAT,12},{5,1,VK_FORMAT_R8G8B8A8_SNORM,16},
        {6,2,VK_FORMAT_R32G32B32A32_SFLOAT,0}};
    input.pVertexAttributeDescriptions=extended;input.vertexAttributeDescriptionCount=std::size(extended);
    for (const auto *candidate:{&small,&large}) {
        auto fixed=project_vertex_uv(*candidate,game,pixel,ordered.words,input);
        CHECK(fixed && fixed->reflection.inputFormat==game.inputFormat);
        CHECK(fixed->reflection.outputFormat==game.outputFormat && graphics_varyings(fixed->reflection,pixel));
        CHECK(link_graphics(*fixed,game,2,linked,extras) && spvtools::SpirvTools(SPV_ENV_VULKAN_1_1).Validate(linked));
    }
    auto offset=vertex(invert,"#define EXTRA 1\n#define ORDERED 1\n#define OFFSET_UV 1\n");
    CHECK(!project_vertex_uv(small,offset.reflection,pixel,offset.words,input));
    pixel.inputFormat[4]=VK_FORMAT_UNDEFINED;
    CHECK(!project_vertex_uv(small,game,pixel,ordered.words,input));
    pixel.inputFormat=game.outputFormat;
    extended[5].format=VK_FORMAT_R8G8B8A8_UINT;
    CHECK(!project_vertex_uv(small,game,pixel,ordered.words,input));
    std::cout<<"projection invertY="<<invert<<" exactIO=1 liveUV=refused invalidInputs=refused\n";
}
}
int main() {
    try {run(false);run(true);return 0;}
    catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
