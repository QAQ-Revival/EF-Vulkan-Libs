#include "predicates.h"
#include "sample_graph.h"
#include <spirv/unified1/GLSL.std.450.h>
#include <unordered_map>

namespace ef {
namespace {
using shader::SampleGraph;
bool input_uv(const SampleGraph &graph,u32 id) {
    if (auto shuffle=graph.op(id,SpvOpVectorShuffle,7)) {
        if (shuffle[3]!=shuffle[4] || shuffle[5]>3 || shuffle[6]>3) return false;
        id=shuffle[3];
    }
    auto value=graph.op(id,SpvOpLoad,4);
    if (!value) return false;
    auto var=graph.op(value[3],SpvOpVariable,4);
    return var && var[3]==SpvStorageClassInput;
}

struct Use {
    u32 slot{},mask{};
    size_t handled{},expected{};
};
struct Source {
    size_t index;
    u32 lanes;
};

u32 vector_width(const SampleGraph &graph,u32 id) {
    if (id>=graph.ids.size() || !graph.ids[id].word) return 0;
    const auto *value=graph.words.data()+graph.ids[id].word;
    if ((value[0]>>16)<3) return 0;
    const auto *type=graph.op(value[1],SpvOpTypeVector,4);
    return type?type[3]:0;
}
}

// Infer a DX write mask only when every consumer is accounted for.
// A sample of unknown width blocks later "first sample" decisions.
std::vector<TextureSample> direct_samples(std::span<const u32> words,const Interface &ps) {
    SampleGraph graph;
    std::vector<Use> uses;
    std::unordered_map<u32,Source> known;
    bool uncertain=false;
    if (!graph.parse(words,[&](const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        const auto op=ins.opcode;
        if ((op==SpvOpImageSampleImplicitLod || op==SpvOpImageSampleExplicitLod) && ins.num_words>=5) {
            if (uncertain) return;
            auto pair=graph.op(p[3],SpvOpSampledImage,5);
            auto load=pair?graph.op(pair[3],SpvOpLoad,4):nullptr;
            if (!load) {uncertain=true;return;}
            int slot=graph.texture(load[3],ps);
            if (slot<0) {uncertain=true;return;}
            if (slot>=24 || !input_uv(graph,p[4])) return;
            if (vector_width(graph,p[2])!=4) {uncertain=true;return;}
            known.emplace(p[2],Source{uses.size(),15u});
            uses.push_back({u32(slot)});
            return;
        }
        if (uses.empty()) return;
        // Follow only component-wise operations on a single source sample.
        // Replaced lanes cannot contribute to its inferred write mask.
        const bool insert=op==SpvOpCompositeInsert && ins.num_words==6 && p[5]<4;
        const bool multiply=op==SpvOpFMul && ins.num_words==5;
        const bool mix=op==SpvOpExtInst && ins.num_words==8 &&
            ins.ext_inst_type==SPV_EXT_INST_TYPE_GLSL_STD_450 && p[4]==GLSLstd450FMix;
        if (op==SpvOpPhi && ins.num_words>=7 && (ins.num_words&1u)) {
            // All predecessors must preserve the same lanes of the same
            // sample. A loop back-edge or an unrelated value is unknown.
            auto first=known.find(p[3]);
            if (first==known.end()) return;
            const auto source=first->second;
            for (u32 i=5;i<ins.num_words;i+=2) {
                auto next=known.find(p[i]);
                if (next==known.end() || next->second.index!=source.index ||
                    next->second.lanes!=source.lanes) return;
            }
            uses[source.index].handled+=(ins.num_words-3)/2;
            known.emplace(p[2],source);
        } else if (insert || multiply || mix) {
            const auto type=graph.op(p[1],SpvOpTypeVector,4);
            if (!type || type[3]!=4) return;
            const u32 begin=insert?4u:mix?5u:3u;
            const u32 end=insert?5u:ins.num_words;
            std::optional<Source> source;
            size_t edges=0;
            for (u32 i=begin;i<end;++i) {
                auto found=known.find(p[i]);
                if (found==known.end()) continue;
                if (source && source->index!=found->second.index) return;
                if (!source) source=found->second;
                else source->lanes|=found->second.lanes;
                ++edges;
            }
            if (!source) return;
            if (insert) source->lanes&=~(1u<<p[5]);
            uses[source->index].handled+=edges;
            if (source->lanes) known.emplace(p[2],*source);
        } else if (op==SpvOpCompositeExtract && ins.num_words==5 && p[4]<4) {
            if (auto item=known.find(p[3]);item!=known.end()) {
                auto &use=uses[item->second.index];
                ++use.handled;use.mask|=item->second.lanes&(1u<<p[4]);
            }
        } else if (op==SpvOpVectorShuffle && ins.num_words>=7) {
            const auto split=vector_width(graph,p[3]);
            if (!split) return;
            for (u32 side=0;side<2;++side) {
                auto item=known.find(p[3+side]);
                if (item==known.end()) continue;
                auto &use=uses[item->second.index];
                ++use.handled;
                for (u32 i=5;i<ins.num_words;++i) {
                    if (p[i]==UINT32_MAX || (p[i]>=split)!=bool(side)) continue;
                    const auto lane=p[i]-(side?split:0u);
                    if (lane<4) use.mask|=item->second.lanes&(1u<<lane);
                }
            }
        } else if (op==SpvOpStore && ins.num_words>=3) {
            auto item=known.find(p[2]);
            auto var=graph.op(p[1],SpvOpVariable,4);
            if (item!=known.end() && var && var[3]==SpvStorageClassOutput) {
                auto &use=uses[item->second.index];
                ++use.handled;use.mask|=item->second.lanes;
            }
        }
    })) return {};
    for (const auto &[id,source]:known) uses[source.index].expected+=graph.ids[id].uses;
    std::vector<TextureSample> result;
    for (const auto &use:uses) {
        auto width=use.handled==use.expected?u32(std::popcount(use.mask)):0u;
        result.push_back({use.slot,width});
        if (!width) break;
    }
    return result;
}
} // namespace ef
