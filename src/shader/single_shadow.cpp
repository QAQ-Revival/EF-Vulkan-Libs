#include "single_shadow.h"
#include "sample_graph.h"
#include <spirv/unified1/GLSL.std.450.h>

namespace ef {
namespace {
struct ShadowGraph:shader::SampleGraph {
    u32 sampleId{},uvId{},killBlock{},block{},sampleCount{},kills{};
    struct Branch {u32 cond,yes,no;};
    std::vector<Branch> branches;
    std::vector<u32> loc0;
    bool unsupported{};

    void inspect(const spv_parsed_instruction_t &ins) {
        auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words==4 && p[2]==SpvDecorationLocation && !p[3])
            loc0.push_back(p[1]);
        if (ins.opcode==SpvOpVariable && ins.num_words>=4 && p[3]==SpvStorageClassInput)
            for (auto id:loc0) if (p[2]==id) uvId=id;
        if (ins.opcode==SpvOpExecutionMode && ins.num_words>=3 && p[2]==SpvExecutionModeEarlyFragmentTests)
            unsupported=true;
        if (ins.opcode>=SpvOpImageSampleImplicitLod && ins.opcode<=SpvOpImageDrefGather) {
            sampleId=ins.result_id;
            ++sampleCount;
        }
        if (ins.opcode==SpvOpLabel) block=p[1];
        if (ins.opcode==SpvOpBranchConditional) branches.push_back({p[1],p[2],p[3]});
        if (ins.opcode==SpvOpKill) {++kills;killBlock=block;}
    }

    bool uniform(u32 id) const {
        if (auto neg=op(id,SpvOpFNegate,4)) id=neg[3];
        if (auto lane=op(id,SpvOpCompositeExtract,5)) id=lane[3];
        auto load=op(id,SpvOpLoad,4);
        auto access=load?op(load[3],SpvOpAccessChain):nullptr;
        if (!access || (access[0]>>16)<5) return false;
        auto cb=op(access[3],SpvOpVariable,4);
        return cb && cb[3]==SpvStorageClassUniform;
    }

    bool times_alpha(u32 a,u32 b) const {
        return (channel(a,3)==sampleId && uniform(b)) || (channel(b,3)==sampleId && uniform(a));
    }

    SingleShadow role(u32 cond) const {
        auto test=op(cond,SpvOpFOrdLessThan,5);
        if (!test) return {};
        auto x=test[3],limit=test[4];
        if (number(limit,0.f)) {
            if (auto fma=op(x,SpvOpExtInst,8);fma && fma[4]==GLSLstd450Fma &&
                times_alpha(fma[5],fma[6]) && uniform(fma[7])) return SingleShadow::Diffuse;
            auto sub=op(x,SpvOpFSub,5);
            if (!sub) return {};
            x=sub[3];limit=sub[4];
        }
        if (!uniform(limit)) return {};
        if (channel(x,0)==sampleId) return SingleShadow::Discard;
        auto mul=op(x,SpvOpFMul,5);
        return mul && times_alpha(mul[3],mul[4])?SingleShadow::Diffuse:SingleShadow::None;
    }

    ShadowSample identify(const Interface &ps) const {
        if (unsupported || kills!=1 || sampleCount!=1 || !sampleId || !uvId) return {};
        u32 gate=0;
        for (auto b:branches) {
            if (b.no==killBlock) return {};
            if (b.yes!=killBlock) continue;
            if (gate) return {};
            gate=b.cond;
        }
        const auto kind=role(gate);
        if (kind==SingleShadow::None) return {};
        auto tap=op(sampleId,SpvOpImageSampleImplicitLod);
        if (!tap || ((tap[0]>>16)!=5 && ((tap[0]>>16)!=7 || tap[5]!=SpvImageOperandsBiasMask))) return {};
        auto coords=tap[4];
        if (auto swizzle=op(coords,SpvOpVectorShuffle,7)) {
            if (swizzle[3]!=swizzle[4] || swizzle[5]!=0 || swizzle[6]!=1) return {};
            coords=swizzle[3];
        }
        auto uv=op(coords,SpvOpLoad,4);
        auto pair=op(tap[3],SpvOpSampledImage,5);
        auto image=pair?op(pair[3],SpvOpLoad,4):nullptr;
        if (!uv || uv[3]!=uvId || !image || ids[image[3]].uses!=1) return {};
        int slot=texture(image[3],ps);
        return slot>=0 && slot<128?ShadowSample{kind,slot}:ShadowSample{};
    }
};
}

ShadowSample single_shadow(std::span<const u32> code,const Interface &ps) {
    if (ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || ps.outputs!=1 || !ps.color0 ||
        !ps.uv0 || ps.complexIO || ps.cb.empty() || ps.t.empty()) return {};
    ShadowGraph graph;
    if (!graph.parse(code,[&](const auto &ins){graph.inspect(ins);})) return {};
    return graph.identify(ps);
}
} // namespace ef
