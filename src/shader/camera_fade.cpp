#include "camera_fade.h"
#include "fragment.h"
#include "sample_graph.h"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>

namespace ef {
namespace {
constexpr float noiseScale=52.9829178f;
struct FadeGraph : shader::SampleGraph {
    u32 fragCoord{};
    const u32 *ext(u32 id,u32 kind,u32 count=6) const {
        auto p=op(id,SpvOpExtInst,count);
        return p && p[4]==kind?p:nullptr;
    }

    // Interleaved gradient noise. A matching constant alone is also common
    // in unrelated dithering, especially material alpha and post-processing.
    bool screen(u32 id) const {
        // Original explicit Mod overrides used the rounded form. Automatic
        // edits must also prove the source is the fragment's screen XY.
        auto floor=ext(id,GLSLstd450Floor);
        if (!fragCoord) return floor!=nullptr;
        if (floor) id=floor[5];
        for (int i=0;i<2;++i) {
            auto scaled=op(id,SpvOpVectorTimesScalar,5);
            if (!scaled) break;
            id=scaled[3];
        }
        auto xy=op(id,SpvOpVectorShuffle,7);
        if (!xy || xy[3]!=xy[4] || xy[5]!=0 || xy[6]!=1) return false;
        auto load=op(xy[3],SpvOpLoad,4);
        return load && load[3]==fragCoord;
    }
    bool noise(u32 id) const {
        auto outer=ext(id,GLSLstd450Fract);
        auto mul=outer?op(outer[5],SpvOpFMul,5):nullptr;
        if (!mul) return false;
        auto inner=ext(number(mul[3],noiseScale)?mul[4]:number(mul[4],noiseScale)?mul[3]:0,GLSLstd450Fract);
        auto dot=inner?op(inner[5],SpvOpDot,5):nullptr;
        auto factors=dot?op(dot[4],SpvOpConstantComposite,5):nullptr;
        return factors && screen(dot[3]) &&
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
    u32 noise_id(u32 value) const {
        auto sub=op(value,SpvOpFSub,5);
        auto select=sub?op(sub[4],SpvOpSelect,6):nullptr;
        if (!select) return 0;
        auto sign=op(select[3],SpvOpFOrdGreaterThanEqual,5);
        auto mag=ext(select[4],GLSLstd450FAbs);
        auto neg=op(select[5],SpvOpFNegate,4);
        if (!sign || sign[3]!=sub[3] || !number(sign[4],0) || !mag || !neg ||
            neg[3]!=select[4] || !noise(mag[5])) return 0;
        return mag[5];
    }
    bool signed_distance(u32 value,u32 other) const {
        const auto n=noise_id(value);
        if (!n) return false;
        auto second=op(other,SpvOpFSub,5);
        return second && second[4]==n && thresholds(op(value,SpvOpFSub,5)[3],second[3]);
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

    // Some hair passes first perform a real texture cutout, then use
    // sqrt(texture.a * scale) as random coverage. Keep zero coverage empty.
    u32 coverage(u32 value) const {
        if (!noise_id(value)) return 0;
        auto root=ext(op(value,SpvOpFSub,5)[3],GLSLstd450Sqrt);
        auto mul=root?op(root[5],SpvOpFMul,5):nullptr;
        if (!mul || !component(mul[4])) return 0;
        auto tex=op(channel(mul[3],3),SpvOpImageSampleImplicitLod);
        return tex && (tex[0]>>16)>=5?root[5]:0;
    }

    // Soft surfaces multiply the intact material alpha by (1 - instance.y)
    // and a second screen-door gate derived from instance.x. Remove only
    // these factors at their final product. No texture test is bypassed.
    u32 opacity(u32 base,u32 gate,u32 &one) const {
        auto select=op(gate,SpvOpSelect,6);
        auto scaled=op(base,SpvOpFMul,5);
        if (!select || !scaled || ids[gate].uses!=1 || !number(select[4],1)) return 0;
        auto test=op(select[3],SpvOpFOrdGreaterThan,5);
        auto inverse=op(scaled[4],SpvOpFSub,5);
        if (!test || !number(test[4],0) || !inverse || !number(inverse[3],1)) return 0;
        auto d=test[3];
        if (auto min=ext(d,GLSLstd450NMin,7);min || (min=ext(d,GLSLstd450FMin,7))) {
            d=min[5];
            auto second=op(min[6],SpvOpFSub,5);
            if (!second || second[3]!=scaled[4] || second[4]!=noise_id(d) || !number(select[5],0)) return 0;
        } else {
            auto alternate=op(select[5],SpvOpFSub,5);
            auto load=alternate?op(alternate[4],SpvOpLoad,4):nullptr;
            auto path=load?op(load[3],SpvOpAccessChain):nullptr;
            auto uniform=path?op(path[3],SpvOpVariable,4):nullptr;
            if (!uniform || uniform[3]!=SpvStorageClassUniform || !number(alternate[3],1)) return 0;
        }
        if (!noise_id(d)) return 0;
        auto distance=component(op(d,SpvOpFSub,5)[3]),other=component(inverse[4]);
        if (!distance || !other || distance[0]!=other[0]) return 0;
        const auto last=(distance[0]>>16)-1;
        if (!std::equal(distance+3,distance+last,other+3) || distance[last]==other[last]) return 0;
        one=select[4];
        return scaled[3];
    }
};
}

VisibleShader visible_shader(std::span<const u32> words) {
    using enum VisibleShader::Kind;
    if (!fragment_header(words) ||
        std::find(words.begin(),words.end(),std::bit_cast<u32>(noiseScale))==words.end()) return {};
    FadeGraph g;
    std::vector<u32> tests,products,guards;
    if (!g.parse(words,[&](const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words==4 && p[2]==SpvDecorationBuiltIn &&
            p[3]==SpvBuiltInFragCoord) g.fragCoord=p[1];
        if (ins.num_words!=5) return;
        if (ins.opcode==SpvOpFOrdLessThan && g.number(p[4],0)) tests.push_back(ins.result_id);
        if (ins.opcode==SpvOpLogicalAnd) guards.push_back(ins.result_id);
        if (ins.opcode==SpvOpFMul && g.op(p[4],SpvOpSelect,6)) products.push_back(ins.result_id);
    }) || !g.fragCoord) return {};
    struct Edit {u32 at,left,right;};
    Edit distance{},hair{},opacity{};
    u32 modes=0;
    for (auto id:tests) {
        if (!g.direct_kill(id)) {
            if (g.ids[id].uses!=1 || std::none_of(guards.begin(),guards.end(),[&](u32 guard) {
                auto p=g.op(guard,SpvOpLogicalAnd,5);
                return p && p[3]==id && g.op(p[4],SpvOpFOrdEqual,5) && g.direct_kill(guard);
            })) continue;
        }
        auto value=words[g.ids[id].word+3];
        const auto coverage=g.coverage(value);
        if (!coverage && !g.fade(value)) continue;
        auto &edit=coverage?hair:distance;
        if (edit.at) return {};
        auto at=g.ids[id].word;
        edit={at,coverage?coverage:words[at+4],words[at+4]};
        modes|=coverage?Coverage:Distance;
    }
    for (auto id:products) {
        auto mul=g.op(id,SpvOpFMul,5);
        u32 one=0;
        auto alpha=g.opacity(mul[3],mul[4],one);
        if (!alpha) continue;
        if (opacity.at) return {};
        opacity={g.ids[id].word,alpha,one};
        modes|=Opacity;
    }
    if (!modes) return {};
    Patched patch{{words.begin(),words.end()},1};
    // Hair colour and depth passes can contain both the camera decision
    // and an independent coverage test. Preserve any other discard.
    if (hair.at) patch.words[hair.at]=(5u<<16)|SpvOpFOrdLessThanEqual;
    for (auto [at,left,right]:{distance,hair,opacity}) if (at) {
        patch.words[at+3]=left;patch.words[at+4]=right;
    }
    std::string error;
    auto checked=validate_fragment(words,std::move(patch),error);
    if (checked.words.empty()) return {};
    return {modes,std::move(checked.words)};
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
