#include "rain.h"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.h>
#include <algorithm>
#include <bit>
#include <utility>

namespace ef {
namespace {
using Words=std::span<const u32>;

struct Sample {
    u32 image,sampler,uv,bias,load;
};
struct Target {
    u32 image{},load{}; // Zero load means the whole descriptor.
};

// Index the original binary. Only count actual ID operands in function
// bodies, excluding decorations, entry point interfaces and literal indices.
struct Module {
    Words words;
    struct Id {
        u32 word{},uses{},set{UINT32_MAX},binding{UINT32_MAX};
    };
    std::vector<Id> ids;
    std::vector<u32> maxima,scales;
    u32 cursor{5};
    bool fragment{},functions{};

    spv_result_t record(const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        if (ins.result_id>=ids.size() || ids[ins.result_id].word) return SPV_ERROR_INVALID_ID;
        if (ins.opcode==SpvOpEntryPoint) {
            if (fragment || p[1]!=SpvExecutionModelFragment) return SPV_ERROR_INVALID_DATA;
            fragment=true;
        }
        if (ins.opcode==SpvOpDecorate && ins.num_words==4) {
            if (p[1]>=ids.size()) return SPV_ERROR_INVALID_ID;
            if (p[2]==SpvDecorationDescriptorSet) ids[p[1]].set=p[3];
            if (p[2]==SpvDecorationBinding) ids[p[1]].binding=p[3];
        }
        if (ins.opcode==SpvOpFunction) functions=true;
        if (functions) for (const auto &operand:std::span(ins.operands,ins.num_operands)) {
            if (operand.type!=SPV_OPERAND_TYPE_ID) continue;
            auto id=p[operand.offset];
            if (id>=ids.size()) return SPV_ERROR_INVALID_ID;
            ++ids[id].uses;
        }
        if (ins.opcode==SpvOpExtInst && ins.ext_inst_type==SPV_EXT_INST_TYPE_GLSL_STD_450 &&
            ins.num_words==7 && (p[4]==GLSLstd450NMax || p[4]==GLSLstd450FMax))
            maxima.push_back(ins.result_id);
        if (ins.opcode==SpvOpVectorTimesScalar) scales.push_back(ins.result_id);
        if (ins.result_id && (ins.opcode!=SpvOpExtInst || ins.ext_inst_type==SPV_EXT_INST_TYPE_GLSL_STD_450))
            ids[ins.result_id].word=cursor;
        cursor+=ins.num_words;
        return SPV_SUCCESS;
    }

    bool read(Words input,const Interface &stage,float marker) {
        if (stage.outputs!=3 || stage.t.empty() || input.size()<5 || input.size()>UINT32_MAX || input[0]!=SpvMagicNumber ||
            !input[3] || input[3]>kDefaultMaxIdBound ||
            std::find(input.begin(),input.end(),std::bit_cast<u32>(marker))==input.end()) return false;
        words=input;
        ids.resize(words[3]);
        spvtools::Context context(SPV_ENV_UNIVERSAL_1_6);
        return spvBinaryParse(context.CContext(),this,words.data(),words.size(),nullptr,
            [](void *self,const spv_parsed_instruction_t *ins) {
                return static_cast<Module *>(self)->record(*ins);
            },nullptr)==SPV_SUCCESS && fragment;
    }

    const u32 *op(u32 id,SpvOp code,u32 count=0) const {
        if (id>=ids.size() || !ids[id].word) return nullptr;
        const auto p=words.data()+ids[id].word;
        return (*p&65535)==u32(code) && (!count || (*p>>16)==count)?p:nullptr;
    }
    bool number(u32 id,float value) const {
        auto c=op(id,SpvOpConstant,4);
        if (!c || c[3]!=std::bit_cast<u32>(value)) return false;
        auto type=op(c[1],SpvOpTypeFloat,3);
        return type && type[2]==32;
    }
    u32 channel(u32 id,u32 lane) const {
        auto extract=op(id,SpvOpCompositeExtract,5);
        return extract && extract[4]==lane?extract[3]:0;
    }
    int texture(u32 variable,const Interface &stage) const {
        auto v=op(variable,SpvOpVariable,4);
        if (!v || v[3]!=SpvStorageClassUniformConstant) return -1;
        const auto &image=ids[variable];
        if (image.set==UINT32_MAX || image.binding==UINT32_MAX) return -1;
        int index=-1;
        for (size_t i=0;i<stage.t.size();++i) {
            const auto &r=stage.t[i];
            if (r.set!=image.set || r.binding!=image.binding) continue;
            if (index>=0 || !r.sampled2D || r.uintImage || r.type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) return -1;
            index=int(i);
        }
        return index;
    }
    std::optional<Sample> sample(u32 id) const {
        auto tap=op(id,SpvOpImageSampleImplicitLod,7);
        if (!tap || tap[5]!=SpvImageOperandsBiasMask) return {};
        auto pair=op(tap[3],SpvOpSampledImage,5);
        if (!pair || ids[tap[3]].uses!=1) return {};
        auto image=op(pair[3],SpvOpLoad,4),sampler=op(pair[4],SpvOpLoad,4);
        if (!image || !sampler || ids[pair[3]].uses!=1) return {};
        return Sample{image[3],sampler[3],tap[4],tap[6],ids[pair[3]].word};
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
