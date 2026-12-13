#include "depth_uv.h"
#include "fragment.h"
#include "graphics.h"
#include "sample_graph.h"
#include <algorithm>

namespace ef {
bool samples_uv0(std::span<const u32> words,const Interface &pixel) {
    if (!pixel.uv0 || pixel.complexIO || !pixel.outputs || pixel.inputFormat[0]!=VK_FORMAT_R32G32_SFLOAT) return false;
    shader::SampleGraph graph;
    std::vector<u32> locations;
    u32 uv=0;
    bool sampled=false;
    if (!graph.parse(words,[&](const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words==4 && p[2]==SpvDecorationLocation && !p[3])
            locations.push_back(p[1]);
        if (ins.opcode==SpvOpVariable && ins.num_words==4 && p[3]==SpvStorageClassInput &&
            std::find(locations.begin(),locations.end(),p[2])!=locations.end()) uv=p[2];
        if (!uv || ins.opcode!=SpvOpImageSampleImplicitLod || ins.num_words<5) return;
        auto coords=graph.op(p[4],SpvOpLoad,4);
        auto pair=graph.op(p[3],SpvOpSampledImage,5);
        auto image=pair?graph.op(pair[3],SpvOpLoad,4):nullptr;
        if (coords && coords[3]==uv && image && graph.texture(image[3],pixel)>=0) sampled=true;
    })) return false;
    return sampled;
}

namespace {
std::vector<u32> empty_depth() {
    std::vector<u32> result;
    const char *body=R"(
OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint Fragment %main "main" %in
OpExecutionMode %main OriginUpperLeft
OpDecorate %in Location 0
%void = OpTypeVoid
%fn = OpTypeFunction %void
%float = OpTypeFloat 32
%uv = OpTypeVector %float 2
%ptr = OpTypePointer Input %uv
%in = OpVariable %ptr Input
%main = OpFunction %void None %fn
%label = OpLabel
OpReturn
OpFunctionEnd
)";
    spvtools::SpirvTools tool(SPV_ENV_VULKAN_1_0);
    if (!tool.Assemble(body,&result) || !tool.Validate(result)) return {};
    return result;
}
}

std::vector<u32> depth_fragment_input(const Interface &vertex,std::span<const u32> target,u32 set) {
    if (vertex.stage!=VK_SHADER_STAGE_VERTEX_BIT || vertex.complexIO || !vertex.position ||
        vertex.outputFormat[0]!=VK_FORMAT_R32G32_SFLOAT) return {};
    if (target.empty()) return empty_depth();
    if (!fragment_header(target)) return {};
    auto ps=reflect(target);
    if (ps.outputs || ps.inputFormat[0] || !graphics_varyings(vertex,ps)) return {};
    for (const auto &r:ps.bindings) if (r.set==set) return {};
    size_t entry=0,types=0,functions=0;
    u32 scalar=0,vec=0,pointer=0,next=target[3];
    if (!next || next>=kDefaultMaxIdBound-3) return {};
    for (size_t i=5;i<target.size();) {
        const auto *p=target.data()+i;
        const auto n=p[0]>>16,op=p[0]&65535;
        if (!n || n>target.size()-i) return {};
        if (op==SpvOpEntryPoint) {
            if (entry || n<5 || n==65535 || p[1]!=SpvExecutionModelFragment) return {};
            entry=i;
        }
        if (op==SpvOpExecutionMode && n>=3 && p[2]==SpvExecutionModeEarlyFragmentTests) return {};
        if (op==SpvOpVariable && n>=4 && p[3]==SpvStorageClassOutput) return {};
        if (!types && SpvOpTypeVoid<=op && op<=SpvOpTypeForwardPointer) types=i;
        if (op==SpvOpTypeFloat && n==3 && p[2]==32) scalar=p[1];
        if (op==SpvOpTypeVector && n==4 && p[2]==scalar && p[3]==2) vec=p[1];
        if (op==SpvOpTypePointer && n==4 && p[2]==SpvStorageClassInput && p[3]==vec) pointer=p[1];
        if (op==SpvOpFunction) {functions=i;break;}
        i+=n;
    }
    if (!entry || types<=entry || functions<=types) return {};
    const u32 extra=next++;
    std::vector<u32> out;
    size_t cursor=0;
    auto copy=[&](size_t end){out.insert(out.end(),target.data()+cursor,target.data()+end);cursor=end;};
    copy(entry+(target[entry]>>16));
    out[entry]+=1u<<16;
    out.push_back(extra);
    copy(types);
    out.insert(out.end(),{(4u<<16)|SpvOpDecorate,extra,SpvDecorationLocation,0});
    copy(functions);
    if (!scalar) out.insert(out.end(),{(3u<<16)|SpvOpTypeFloat,scalar=next++,32});
    if (!vec) out.insert(out.end(),{(4u<<16)|SpvOpTypeVector,vec=next++,scalar,2});
    if (!pointer) out.insert(out.end(),{(4u<<16)|SpvOpTypePointer,pointer=next++,SpvStorageClassInput,vec});
    out.insert(out.end(),{(4u<<16)|SpvOpVariable,pointer,extra,SpvStorageClassInput});
    copy(target.size());
    out[3]=next;
    std::string error;
    auto extended=validate_fragment(target,{std::move(out),1},error);
    if (extended.words.empty() || !graphics_varyings(vertex,reflect(extended.words))) return {};
    return std::move(extended.words);
}
} // namespace ef
