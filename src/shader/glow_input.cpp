#include "glow_input.h"
#include "sample_graph.h"
#include <unordered_map>

namespace ef {
GlowInput glow_input(std::span<const u32> words,const Interface &ps) {
    if (ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || ps.outputs!=3 || !ps.color0 ||
        ps.uv0 || ps.inputFormat[0] || ps.complexIO) return {};

    GlowInput result;
    for (u32 i=1;i<ps.inputFormat.size();++i)
        if (ps.inputFormat[i]==VK_FORMAT_R32G32_SFLOAT || ps.inputFormat[i]==VK_FORMAT_R32G32B32A32_SFLOAT)
            result.varying|=1u<<i;

    // A vector location alone says nothing about UV semantics. Only
    // report direct 2D sample coordinates, without rewriting any inputs.
    shader::SampleGraph graph;
    std::unordered_map<u32,u32> locations;
    if (!graph.parse(words,[&](const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words==4 && p[2]==SpvDecorationLocation)
            locations.emplace(p[1],p[3]);
        if ((ins.opcode!=SpvOpImageSampleImplicitLod && ins.opcode!=SpvOpImageSampleExplicitLod) ||
            ins.num_words<5) return;
        auto pair=graph.op(p[3],SpvOpSampledImage,5);
        auto image=pair?graph.op(pair[3],SpvOpLoad,4):nullptr;
        if (!image || graph.texture(image[3],ps)<0) return;
        auto coord=p[4];
        if (auto xy=graph.op(coord,SpvOpVectorShuffle,7)) {
            if (xy[3]!=xy[4] || xy[5]!=0 || xy[6]!=1) return;
            coord=xy[3];
        }
        auto load=graph.op(coord,SpvOpLoad,4);
        auto input=load?graph.op(load[3],SpvOpVariable,4):nullptr;
        if (!input || input[3]!=SpvStorageClassInput) return;
        auto loc=locations.find(input[2]);
        if (loc!=locations.end() && loc->second<ps.inputFormat.size()) result.sampled|=1u<<loc->second;
    })) return {};
    if (result.varying || result.sampled) return result;

    // The reflection sample list omits fetches and indirect reads. Require
    // every live descriptor to be a uniform, sampler or volume image.
    for (const auto &b:ps.bindings) {
        if (!b.id || b.id>=graph.ids.size()) return result;
        if (!graph.ids[b.id].uses || b.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER ||
            b.type==VK_DESCRIPTOR_TYPE_SAMPLER) continue;
        if (b.type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || b.descriptors!=1) return result;
        auto var=graph.op(b.id,SpvOpVariable,4);
        auto ptr=var?graph.op(var[1],SpvOpTypePointer,4):nullptr;
        auto type=ptr?graph.op(ptr[3],SpvOpTypeImage):nullptr;
        if (!type || (type[0]>>16)<9 || type[3]!=SpvDim3D || type[5]) return result;
    }
    result.noSurface=true;
    return result;
}
}
