#include "camera_fade.h"
#include "sample_graph.h"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>

namespace ef {
namespace {
constexpr float noiseScale=52.9829178f;
struct FadeGraph : shader::SampleGraph {
    const u32 *ext(u32 id,u32 kind,u32 count=6) const {
        auto p=op(id,SpvOpExtInst,count);
        return p && p[4]==kind?p:nullptr;
    }

    // Interleaved gradient noise. A matching constant alone is also common
    // in unrelated dithering, especially material alpha and post-processing.
    bool noise(u32 id) const {
        auto outer=ext(id,GLSLstd450Fract);
        auto mul=outer?op(outer[5],SpvOpFMul,5):nullptr;
        if (!mul) return false;
        auto inner=ext(number(mul[3],noiseScale)?mul[4]:number(mul[4],noiseScale)?mul[3]:0,GLSLstd450Fract);
        auto dot=inner?op(inner[5],SpvOpDot,5):nullptr;
        auto factors=dot?op(dot[4],SpvOpConstantComposite,5):nullptr;
        return factors && ext(dot[3],GLSLstd450Floor) &&
               number(factors[3],0.06711056f) && number(factors[4],0.00583715f);
    }

    const u32 *component(u32 id) const {
        auto load=op(id,SpvOpLoad,4);
        auto path=load?op(load[3],SpvOpAccessChain):nullptr;
        if (!path || (path[0]>>16)<6) return nullptr;
        auto base=op(path[3],SpvOpVariable,4);
        return base && (base[3]==SpvStorageClassUniform || base[3]==SpvStorageClassStorageBuffer)?path:nullptr;
    }

    // All three thresholds come from different lanes of the same instance
    // record. A texture-derived signed distance is used by hair coverage.
    bool thresholds(u32 distance,u32 limit) const {
        auto inv=op(limit,SpvOpFSub,5);
        if (!inv || !number(inv[3],1)) return false;
        auto max=ext(inv[4],GLSLstd450NMax,7);
        if (!max) max=ext(inv[4],GLSLstd450FMax,7);
        if (!max) return false;
        auto d=component(distance),a=component(max[5]),b=component(max[6]);
        if (!d || !a || !b || d[0]!=a[0] || d[0]!=b[0]) return false;
        const u32 lane=(d[0]>>16)-1;
        return std::equal(d+3,d+lane,a+3) && std::equal(d+3,d+lane,b+3) &&
               d[lane]!=a[lane] && d[lane]!=b[lane] && a[lane]!=b[lane];
    }

    // d - (d >= 0 ? abs(n) : -abs(n)), min'd with a second
    // threshold minus the same n. Never remove a combined alpha test.
    bool signed_distance(u32 value,u32 other) const {
        auto sub=op(value,SpvOpFSub,5);
        auto select=sub?op(sub[4],SpvOpSelect,6):nullptr;
        if (!select) return false;
        auto sign=op(select[3],SpvOpFOrdGreaterThanEqual,5);
        auto mag=ext(select[4],GLSLstd450FAbs);
        auto neg=op(select[5],SpvOpFNegate,4);
        if (!sign || sign[3]!=sub[3] || !number(sign[4],0) || !mag || !neg ||
            neg[3]!=select[4] || !noise(mag[5])) return false;
        auto second=op(other,SpvOpFSub,5);
        return second && second[4]==mag[5] && thresholds(sub[3],second[3]);
    }

    bool fade(u32 value) const {
        auto min=ext(value,GLSLstd450NMin,7);
        if (!min) min=ext(value,GLSLstd450FMin,7);
        if (!min) return false;
        return signed_distance(min[5],min[6]) || signed_distance(min[6],min[5]);
    }

    bool direct_kill(u32 id) const {
        const auto uses=ids[id].uses;
        if (uses!=1 && uses!=2) return false;
        // Some passes emit the same discard twice in consecutive blocks.
        // Account for every consumer before changing this boolean.
        for (u32 i=0;i<uses;++i) {
            const auto index=ids[id].word+5+i*12;
            if (index+12>words.size()) return false;
            auto p=words.data()+index;
            if (p[0]!=((3u<<16)|SpvOpSelectionMerge) || p[2]!=SpvSelectionControlMaskNone ||
                p[3]!=((4u<<16)|SpvOpBranchConditional) || p[4]!=id || p[6]!=p[1] ||
                p[7]!=((2u<<16)|SpvOpLabel) || p[8]!=p[5] || p[9]!=((1u<<16)|SpvOpKill) ||
                p[10]!=((2u<<16)|SpvOpLabel) || p[11]!=p[1]) return false;
        }
        return true;
    }
};
}

u32 camera_fade_operand(std::span<const u32> words) {
    if (std::find(words.begin(),words.end(),std::bit_cast<u32>(noiseScale))==words.end()) return 0;
    FadeGraph graph;
    std::vector<u32> candidates;
    if (!graph.parse(words,[&](const spv_parsed_instruction_t &ins) {
        if (ins.opcode==SpvOpFOrdLessThan && ins.num_words==5 && graph.number(ins.words[4],0))
            candidates.push_back(ins.result_id);
    })) return 0;
    u32 edit=0;
    for (auto id:candidates) {
        if (!graph.direct_kill(id) || !graph.fade(words[graph.ids[id].word+3])) continue;
        if (edit) return 0;
        edit=graph.ids[id].word+3;
    }
    return edit;
}
}
