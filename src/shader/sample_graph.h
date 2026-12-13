#pragma once
#include "shader.h"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.h>
#include <bit>
#include <optional>

namespace ef::shader {
// Index the original binary. Only count actual ID operands in function
// bodies, excluding decorations, entry point interfaces and literal indices.
struct SampleGraph {
    using Words=std::span<const u32>;
    struct Sample {
        u32 image,sampler,uv,bias,load;
    };
    Words words;
    struct Id {
        u32 word{},uses{},set{UINT32_MAX},binding{UINT32_MAX};
    };
    std::vector<Id> ids;
    u32 cursor{5};
    SpvExecutionModel model=SpvExecutionModelFragment;
    bool entry{},functions{};

    spv_result_t record(const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        if (ins.result_id>=ids.size() || ids[ins.result_id].word) return SPV_ERROR_INVALID_ID;
        if (ins.opcode==SpvOpEntryPoint) {
            if (entry || p[1]!=model) return SPV_ERROR_INVALID_DATA;
            entry=true;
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
        if (ins.result_id && (ins.opcode!=SpvOpExtInst || ins.ext_inst_type==SPV_EXT_INST_TYPE_GLSL_STD_450))
            ids[ins.result_id].word=cursor;
        cursor+=ins.num_words;
        return SPV_SUCCESS;
    }

    template<class Visitor>
    bool parse(Words input,Visitor visit,SpvExecutionModel expected=SpvExecutionModelFragment) {
        model=expected;
        if (input.size()<5 || input.size()>UINT32_MAX || input[0]!=SpvMagicNumber ||
            !input[3] || input[3]>kDefaultMaxIdBound) return false;
        words=input;
        ids.resize(words[3]);
        struct Pass {SampleGraph &graph;Visitor &visit;} pass{*this,visit};
        spvtools::Context context(SPV_ENV_UNIVERSAL_1_6);
        return spvBinaryParse(context.CContext(),&pass,words.data(),words.size(),nullptr,
            [](void *self,const spv_parsed_instruction_t *ins) {
                auto &pass=*static_cast<Pass *>(self);
                auto status=pass.graph.record(*ins);
                if (status==SPV_SUCCESS) pass.visit(*ins);
                return status;
            },nullptr)==SPV_SUCCESS && entry;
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
};
}
