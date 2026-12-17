#include "shader/vertex_passthrough.h"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.h>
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
// Re-encode a direct float2 input without relying on whether the HLSL
// compiler folds identity shuffles and component constructors.
std::vector<u32> copy_pair(std::vector<u32> w,bool swap) {
    u32 input=0,scalar=0;
    for (size_t i=5;i<w.size();i+=w[i]>>16) {
        const auto code=w[i]&65535;
        if (code==SpvOpDecorate && w[i+2]==SpvDecorationLocation && w[i+3]==4) {
            const auto id=w[i+1];
            for (size_t j=5;j<w.size();j+=w[j]>>16)
                if ((w[j]&65535)==SpvOpVariable && w[j+2]==id && w[j+3]==SpvStorageClassInput) input=id;
        }
        if (code==SpvOpTypeFloat && w[i+2]==32) scalar=w[i+1];
        if (code!=SpvOpLoad || !input || w[i+3]!=input) continue;
        const auto pair=w[i+1],result=w[i+2],value=w[3];
        w[3]+=5;
        w[i+2]=value;
        w.insert(w.begin()+i+(w[i]>>16),{
            (4u<<16)|SpvOpCopyObject,pair,value+1,value,
            (7u<<16)|SpvOpVectorShuffle,pair,value+2,value+1,value+1,0u,1u,
            (5u<<16)|SpvOpCompositeExtract,scalar,value+3,value+2,u32(swap),
            (5u<<16)|SpvOpCompositeExtract,scalar,value+4,value+2,u32(!swap),
            (5u<<16)|SpvOpCompositeConstruct,pair,result,value+3,value+4});
        CHECK(spvtools::SpirvTools(SPV_ENV_VULKAN_1_1).Validate(w));
        return w;
    }
    throw std::runtime_error("missing coordinate");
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
    // Some passes read a packed normal and the following vector from
    // identical bytes without an OpDot. The author still reconstructs it.
    auto alias=[&](const GraphicsSource &s){return project_vertex_uv(s,other.reflection,ps,other.words,input);};
    const auto savedUV=attrs[1],savedNormal=attrs[4],savedPrevious=attrs[5];
    attrs[1].format=VK_FORMAT_R32G32_SFLOAT;
    attrs[4]={4,1,VK_FORMAT_R8G8B8A8_SNORM,16};
    attrs[5]={5,1,VK_FORMAT_R8G8B8A8_SNORM,16};
    CHECK(alias(large));
    CHECK(!alias(vertex(invert,"#define EXTRA 1\n#define LIVE_UV 1\n")));
    CHECK(!alias(vertex(invert,"#define EXTRA 1\n#define NO_DOT 1\n")));
    attrs[5].offset=12;
    CHECK(!alias(large));
    attrs[5].offset=16;attrs[5].binding=2;
    CHECK(!alias(large));
    attrs[5].binding=1;attrs[5].format=VK_FORMAT_R8G8B8A8_UNORM;
    CHECK(!alias(large));
    attrs[4]={4,1,VK_FORMAT_R32G32_SFLOAT,8};
    attrs[5]={5,1,VK_FORMAT_R32G32_SFLOAT,8};
    CHECK(!alias(large));
    bindings[1].stride=16;
    CHECK(alias(large));
    bindings[1].stride=20;
    attrs[1]=savedUV;attrs[4]=savedNormal;attrs[5]=savedPrevious;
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
    auto rebuilt=copy_pair(ordered.words,false),swapped=copy_pair(ordered.words,true);
    CHECK(project_vertex_uv(small,game,pixel,rebuilt,input));
    CHECK(!project_vertex_uv(small,game,pixel,swapped,input));
    CHECK(!project_vertex_uv(small,offset.reflection,pixel,offset.words,input));
    const auto previous=extended[6];
    auto noDot=vertex(invert,"#define EXTRA 1\n#define ORDERED 1\n#define NO_DOT 1\n");
    CHECK(!project_vertex_uv(small,game,pixel,noDot.words,input));
    extended[6]={6,1,VK_FORMAT_R8G8B8A8_SNORM,16};
    extended[4].format=VK_FORMAT_R32G32_SFLOAT;
    extended[4].offset=8;
    for (const auto *candidate:{&small,&large}) {
        auto fixed=project_vertex_uv(*candidate,game,pixel,noDot.words,input);
        CHECK(fixed && fixed->reflection.inputFormat==game.inputFormat && graphics_varyings(fixed->reflection,pixel));
    }
    CHECK(!project_vertex_uv(small,offset.reflection,pixel,offset.words,input));
    for (u32 i=4;i<=6;++i) extended[i]={i,1,VK_FORMAT_R32G32_SFLOAT,0};
    CHECK(project_vertex_uv(small,game,pixel,noDot.words,input));
    extended[4].offset=8;
    CHECK(!project_vertex_uv(small,game,pixel,noDot.words,input));
    extended[6]=previous;
    extended[4]={4,1,VK_FORMAT_R16G16_SFLOAT,12};
    extended[5]={5,1,VK_FORMAT_R8G8B8A8_SNORM,16};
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
