#include "predicates.h"
#include "sample_graph.h"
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
    u32 id{},slot{},mask{},handled{};
};
}

// Infer a DX write mask only when every consumer is accounted for.
// A sample of unknown width blocks later "first sample" decisions.
std::vector<TextureSample> direct_samples(std::span<const u32> words,const Interface &ps) {
    SampleGraph graph;
    std::vector<Use> uses;
    std::unordered_map<u32,size_t> known;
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
            known.emplace(p[2],uses.size());
            uses.push_back({p[2],u32(slot)});
            return;
        }
        if (uses.empty()) return;
        if (op==SpvOpCompositeExtract && ins.num_words==5 && p[4]<4) {
            if (auto item=known.find(p[3]);item!=known.end()) {
                auto &use=uses[item->second];
                ++use.handled;use.mask|=1u<<p[4];
            }
        } else if (op==SpvOpVectorShuffle && ins.num_words>=7) {
            for (u32 side=0;side<2;++side) {
                auto item=known.find(p[3+side]);
                if (item==known.end()) continue;
                auto &use=uses[item->second];
                ++use.handled;
                for (u32 i=5;i<ins.num_words;++i)
                    if (p[i]/4==side) use.mask|=1u<<(p[i]%4);
            }
        } else if (op==SpvOpStore && ins.num_words>=3) {
            auto item=known.find(p[2]);
            auto var=graph.op(p[1],SpvOpVariable,4);
            if (item!=known.end() && var && var[3]==SpvStorageClassOutput) {
                auto &use=uses[item->second];
                ++use.handled;use.mask=15;
            }
        }
    })) return {};
    std::vector<TextureSample> result;
    for (const auto &use:uses) {
        auto width=use.handled==graph.ids[use.id].uses?u32(std::popcount(use.mask)):0u;
        result.push_back({use.slot,width});
        if (!width) break;
    }
    return result;
}
} // namespace ef
