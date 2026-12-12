#include "predicates.h"
#include "sample_graph.h"
#include <algorithm>

namespace ef {
namespace {
struct CopyGraph : shader::SampleGraph {
    u32 output{},source{};
    bool input(u32 id) const {
        auto load=op(id,SpvOpLoad,4);
        auto var=load?op(load[3],SpvOpVariable,4):nullptr;
        return var && var[3]==SpvStorageClassInput;
    }
    u32 binding(u32 id) const {
        auto load=op(id,SpvOpLoad,4);
        auto var=load?op(load[3],SpvOpVariable,4):nullptr;
        return var && var[3]==SpvStorageClassUniformConstant?var[2]:0;
    }
    bool level(u32 id,u32 block) const {
        if (auto lane=op(id,SpvOpCompositeExtract,5)) {
            if (lane[4]>=4) return false;
            id=lane[3];
        }
        auto load=op(id,SpvOpLoad,4);
        if (!load) return false;
        auto chain=op(load[3],SpvOpAccessChain);
        if (!chain) chain=op(load[3],SpvOpInBoundsAccessChain);
        if (!chain || chain[3]!=block || (chain[0]>>16)<5) return false;
        for (u32 i=4;i<(chain[0]>>16);++i) if (!op(chain[i],SpvOpConstant,4)) return false;
        return true;
    }
};
}

// The direct DXBC copy rule describes a single unmodified float4 sampled
// at a linear UV and a uniform mip, with no additional colour or depth writes.
bool direct_lod_copy(std::span<const u32> words,const Interface &ps) {
    if (ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || ps.complexIO || ps.outputs!=1 || !ps.color0 ||
        ps.t.size()!=1 || ps.cb.size()!=1 || ps.cb[0].indexed || ps.bindings.size()!=3 ||
        !ps.t[0].sampled2D || ps.t[0].uintImage || ps.t[0].type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
        ps.inputFormat[0]!=VK_FORMAT_R32G32_SFLOAT || words.size()>4096) return false;
    for (size_t i=1;i<ps.inputFormat.size();++i) if (ps.inputFormat[i] || ps.outputFormat[i]) return false;
    u32 sampler=0;
    for (const auto &b:ps.bindings) {
        if (b.descriptors!=1) return false;
        if (b.type==VK_DESCRIPTOR_TYPE_SAMPLER) sampler=b.id;
    }
    if (!sampler) return false;

    CopyGraph graph;
    bool valid=true;
    u32 sample{},uv{},output{};
    unsigned returns{},functions{};
    if (!graph.parse(words,[&](const spv_parsed_instruction_t &ins) {
        auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words>=3 &&
            (p[2]==SpvDecorationFlat || p[2]==SpvDecorationNoPerspective ||
             p[2]==SpvDecorationCentroid || p[2]==SpvDecorationSample)) valid=false;
        if (ins.opcode==SpvOpVariable && ins.num_words>=4 && p[3]==SpvStorageClassInput) {
            if (uv) valid=false;
            uv=p[2];
        }
        if (ins.opcode==SpvOpVariable && ins.num_words>=4 && p[3]==SpvStorageClassOutput) {
            if (output) valid=false;
            output=p[2];
        }
        if (!graph.functions) return;
        switch (ins.opcode) {
        case SpvOpFunction:++functions;break;
        case SpvOpLabel:case SpvOpFunctionEnd:case SpvOpLine:case SpvOpNoLine:
        case SpvOpLoad:case SpvOpAccessChain:case SpvOpInBoundsAccessChain:
        case SpvOpSampledImage:case SpvOpCompositeExtract:break;
        case SpvOpImageSampleExplicitLod:
            if (sample || ins.num_words!=7 || p[5]!=SpvImageOperandsLodMask) valid=false;
            sample=p[2];
            break;
        case SpvOpStore:
            if (graph.output || ins.num_words!=3) valid=false;
            graph.output=p[1];graph.source=p[2];
            break;
        case SpvOpReturn:++returns;break;
        default:valid=false;break;
        }
    }) || !valid || returns!=1 || functions!=1 || !output || !uv ||
        graph.output!=output || graph.source!=sample || !sample) return false;
    auto tap=graph.op(sample,SpvOpImageSampleExplicitLod,7);
    auto pair=tap?graph.op(tap[3],SpvOpSampledImage,5):nullptr;
    return pair && graph.binding(pair[3])==ps.t[0].id && graph.binding(pair[4])==sampler &&
           graph.input(tap[4]) && graph.level(tap[6],ps.cb[0].id);
}
}
