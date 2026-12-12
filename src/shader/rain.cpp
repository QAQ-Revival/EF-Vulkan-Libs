#include "rain.h"
#include "sample_graph.h"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <bit>
#include <utility>

namespace ef {
namespace {
using Words=std::span<const u32>;

struct Target {
    u32 image{},load{}; // Zero load means the whole descriptor.
};

struct Module : shader::SampleGraph {
    std::vector<u32> maxima,scales;
    bool read(Words input,const Interface &stage,float marker) {
        if (stage.outputs!=3 || stage.t.empty() ||
            std::find(input.begin(),input.end(),std::bit_cast<u32>(marker))==input.end()) return false;
        return parse(input,[&](const spv_parsed_instruction_t &ins) {
            const auto p=ins.words;
            if (ins.opcode==SpvOpExtInst && ins.ext_inst_type==SPV_EXT_INST_TYPE_GLSL_STD_450 &&
                ins.num_words==7 && (p[4]==GLSLstd450NMax || p[4]==GLSLstd450FMax))
                maxima.push_back(ins.result_id);
            if (ins.opcode==SpvOpVectorTimesScalar) scales.push_back(ins.result_id);
        });
    }

    // Both SmoothSteps subtract the same blend's alpha from their edges.
    // The other triplanar layer feeds blue into a different curve.
    u32 threshold(u32 id,float lower) const {
        auto step=op(id,SpvOpExtInst,8);
        if (!step || step[4]!=GLSLstd450SmoothStep) return 0;
        auto lo=op(step[5],SpvOpFSub,5),hi=op(step[6],SpvOpFSub,5);
        if (!lo || !hi || !number(lo[3],lower) || !number(hi[3],1.1f)) return 0;
        auto blend=channel(lo[4],3);
        return blend==channel(hi[4],3)?blend:0;
    }
    u32 triplanar(u32 blend) const {
        auto sum=op(blend,SpvOpFAdd,5);
        if (!sum) return 0;
        auto two=op(sum[3],SpvOpFAdd,5);
        auto third=sum[4];
        if (!two) {two=op(sum[4],SpvOpFAdd,5);third=sum[3];}
        if (!two) return 0;
        // Each projection uses the weight of its missing axis.
        constexpr u32 planes[][2]={{2,1},{0,2},{0,1}};
        u32 seen=0,position=0,weights=0,image=0,sampler=0,bias=0;
        for (auto term:{two[3],two[4],third}) {
            auto mul=op(term,SpvOpVectorTimesScalar,5);
            if (!mul || ids[mul[3]].uses!=1) return 0;
            auto weight=op(mul[4],SpvOpCompositeExtract,5);
            auto tap=sample(mul[3]);
            if (!weight || weight[4]>=3 || !tap) return 0;
            auto uv=op(tap->uv,SpvOpVectorShuffle,7);
            auto axis=weight[4];
            if (!uv || uv[3]!=uv[4] || uv[5]!=planes[axis][0] || uv[6]!=planes[axis][1]) return 0;
            if (seen && (position!=uv[3] || weights!=weight[3] || image!=tap->image ||
                sampler!=tap->sampler || bias!=tap->bias)) return 0;
            seen|=1u<<axis;
            position=uv[3];weights=weight[3];image=tap->image;sampler=tap->sampler;bias=tap->bias;
        }
        // Rebinding a descriptor affects every load, including unrelated uses.
        return seen==7 && ids[image].uses==3?image:0;
    }

    // Return the argument of fract in uv + (0, fract(...)).
    u32 phase(u32 coords,u32 uv) const {
        auto add=op(coords,SpvOpFAdd,5);
        if (!add || add[3]!=uv) return 0;
        auto offset=op(add[4],SpvOpCompositeConstruct,5);
        if (!offset || !number(offset[3],0.f)) return 0;
        auto fract=op(offset[4],SpvOpExtInst,6);
        return fract && fract[4]==GLSLstd450Fract?fract[5]:0;
    }
    bool scrolling(u32 base,u32 shifted,u32 uv) const {
        auto input=op(uv,SpvOpLoad,4);
        auto source=input?op(input[3],SpvOpVariable,4):nullptr;
        if (!source || source[3]!=SpvStorageClassInput) return false;
        auto time=phase(base,uv);
        auto mul=op(time,SpvOpFMul,5),add=op(phase(shifted,uv),SpvOpFAdd,5);
        if (!mul || !number(mul[4],0.8f) || !add || add[3]!=time || !number(add[4],0.005f)) return false;
        auto load=op(mul[3],SpvOpLoad,4);
        auto path=load?op(load[3],SpvOpAccessChain):nullptr;
        auto block=path?op(path[3],SpvOpVariable,4):nullptr;
        return block && block[3]==SpvStorageClassUniform;
    }
    std::optional<Sample> animated(u32 id) const {
        // float4(base.rg, shifted.a, base.a).zw * mask(uv).b
        auto scale=op(id,SpvOpVectorTimesScalar,5);
        auto pair=op(scale[3],SpvOpVectorShuffle,7);
        if (!pair || pair[3]!=pair[4] || pair[5]!=2 || pair[6]!=3) return {};
        auto mix=op(pair[3],SpvOpCompositeConstruct,7);
        if (!mix) return {};
        auto first=channel(mix[3],0),second=channel(mix[5],3);
        if (!first || !second || channel(mix[4],1)!=first || channel(mix[6],3)!=first) return {};
        auto base=sample(first),shifted=sample(second),mask=sample(channel(scale[4],2));
        if (!base || !shifted || !mask || base->image!=shifted->image ||
            base->sampler!=shifted->sampler || base->sampler!=mask->sampler ||
            base->bias!=shifted->bias || base->bias!=mask->bias ||
            base->load>=shifted->load || !scrolling(base->uv,shifted->uv,mask->uv)) return {};
        return base;
    }

    // A module with competing targets must not depend on which API the
    // caller tried first. Multiple uses of the same target are harmless.
    Target target() const {
        Target found;
        for (auto id:maxima) {
            if (!ids[id].uses) continue;
            auto peak=op(id,SpvOpExtInst,7);
            for (auto [a,b]:{std::pair{peak[5],peak[6]},std::pair{peak[6],peak[5]}}) {
                auto blend=threshold(a,0.8f);
                if (!blend || blend!=threshold(b,0.45f)) continue;
                auto image=triplanar(blend);
                if (!image) continue;
                if (found.image && found.image!=image) return {};
                found.image=image;
            }
        }
        for (auto id:scales) {
            if (!ids[id].uses) continue;
            auto tap=animated(id);
            if (!tap) continue;
            if (found.image && found.load!=tap->load) return {};
            found={tap->image,tap->load};
        }
        return found;
    }
};
}

int rain_texture(Words words,const Interface &stage) {
    Module module;
    if (!module.read(words,stage,1.1f)) return -1;
    auto target=module.target();
    return target.load?-1:module.texture(target.image,stage);
}

std::optional<RainSample> rain_sample(Words words,const Interface &stage) {
    Module module;
    if (!module.read(words,stage,0.005f)) return {};
    auto target=module.target();
    if (!target.load) return {};
    auto index=module.texture(target.image,stage);
    if (index<0) return {};
    return RainSample{index,target.image,target.load};
}
}
