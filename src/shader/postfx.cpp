#include "postfx.h"
#include "fragment.h"
#include "patch.h"
#include "sample_graph.h"
#include <algorithm>

namespace ef {
namespace {
// The final post-processing programs end in a LogC grading step. Requiring
// both of its constants keeps the search out of unrelated screen passes.
constexpr u32 logScale=0x40B1C71D,logOffset=0x3EC5A683,sixth=0x3E2AAAAB;

bool contains(std::span<const u32> words,u32 value) {
    return std::find(words.begin()+5,words.end(),value)!=words.end();
}

struct PostGraph : shader::SampleGraph {
    // The image variable read by .rgb of one explicit-LOD sample, else zero.
    u32 rgb(u32 id) const {
        auto s=op(id,SpvOpVectorShuffle,8);
        if (!s || s[3]!=s[4] || s[5]!=0 || s[6]!=1 || s[7]!=2) return 0;
        auto tap=op(s[3],SpvOpImageSampleExplicitLod);
        auto pair=tap?op(tap[3],SpvOpSampledImage,5):nullptr;
        auto image=pair?op(pair[3],SpvOpLoad,4):nullptr;
        return image?image[3]:0;
    }
    bool splat(u32 id,u32 bits) const {
        auto c=op(id,SpvOpConstantComposite,6);
        if (!c) return false;
        for (int i=3;i<6;++i) {
            auto k=op(c[i],SpvOpConstant,4);
            if (!k || k[3]!=bits) return false;
        }
        return true;
    }
};

// sum = centre; repeat sum += tap(uv - offset); result = sum * 1/6.
// Adding the centre in place of each tap leaves exactly the centre colour.
PostfxEdit radial_blur(std::span<const u32> words) {
    PostGraph g;
    std::vector<u32> scaled;
    if (!g.parse(words,[&](const spv_parsed_instruction_t &ins) {
        if (ins.opcode==SpvOpFMul && ins.num_words==5) scaled.push_back(ins.result_id);
    })) return {};
    u32 at=0,centre=0;
    for (auto id:scaled) {
        auto mul=g.op(id,SpvOpFMul,5);
        if (!mul || !g.splat(mul[4],sixth)) continue;
        auto phi=g.op(mul[3],SpvOpPhi,7);
        if (!phi) continue;
        for (int first:{3,5}) {
            const u32 start=phi[first],next=phi[first==3?5:3];
            auto add=g.op(next,SpvOpFAdd,5);
            const auto image=g.rgb(start);
            if (!add || !image || add[3]!=mul[3] || add[4]==start || g.rgb(add[4])!=image) continue;
            if (at) return {}; // Two candidates: the program is not the one recognised.
            at=g.ids[next].word+4;
            centre=start;
        }
    }
    if (!at) return {};
    Patched patch{{words.begin(),words.end()},1};
    patch.words[at]=centre;
    std::string error;
    auto checked=validate_fragment(words,std::move(patch),error);
    if (checked.words.empty()) return {};
    return {Postfx::RadialBlur,std::move(checked.words)};
}
}

PostfxEdit postfx_edit(std::span<const u32> words) {
    if (!fragment_header(words) || !contains(words,logScale) || !contains(words,logOffset)) return {};
    try {
        if (contains(words,sixth)) return radial_blur(words);
    } catch (...) {}
    return {};
}

const char *postfx_name(Postfx effect) {
    switch (effect) {
    case Postfx::RadialBlur: return "radial_blur";
    default: return "none";
    }
}
}
