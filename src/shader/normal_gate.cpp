#include "normal_gate.h"
#include "fragment.h"
#include "sample_graph.h"
#include <spirv/unified1/GLSL.std.450.h>
#include <unordered_map>
#include <unordered_set>

namespace ef {
namespace {
struct NormalGraph:shader::SampleGraph {
    const Interface &vs;
    std::unordered_map<u32,u32> locations;
    std::map<std::pair<u32,u32>,u32> offsets;
    std::unordered_map<u32,u32> strides;
    std::vector<u32> tests;
    std::unordered_set<u32> used;
    explicit NormalGraph(const Interface &input):vs(input) {}

    void inspect(const spv_parsed_instruction_t &ins) {
        auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words==4) {
            if (p[2]==SpvDecorationLocation) locations[p[1]]=p[3];
            if (p[2]==SpvDecorationArrayStride) strides[p[1]]=p[3];
        }
        if (ins.opcode==SpvOpMemberDecorate && ins.num_words==5 && p[3]==SpvDecorationOffset)
            offsets[{p[1],p[2]}]=p[4];
        if (ins.opcode==SpvOpFOrdGreaterThan || ins.opcode==SpvOpFOrdLessThan)
            tests.push_back(ins.result_id);
    }

    // CB3 must expose the last row's x component through constant indices.
    // Resolve the block offsets rather than assuming a particular HLSL packing.
    bool control(u32 value) const {
        if (auto lane=channel(value,0)) value=lane;
        auto load=op(value,SpvOpLoad,4);
        auto path=load?op(load[3],SpvOpAccessChain):nullptr;
        if (!path || path[3]!=vs.cb[3].id) return false;
        auto root=op(path[3],SpvOpVariable,4);
        auto ptr=root?op(root[1],SpvOpTypePointer,4):nullptr;
        if (!ptr || ptr[2]!=SpvStorageClassUniform) return false;
        uint64_t offset=0;
        u32 type=ptr[3];
        for (u32 i=4;i<path[0]>>16;++i) {
            auto index=op(path[i],SpvOpConstant,4);
            if (!index) return false;
            auto k=index[3];
            if (auto m=op(type,SpvOpTypeStruct)) {
                auto where=offsets.find({type,k});
                if (where==offsets.end() || k>=(m[0]>>16)-2) return false;
                offset+=where->second;
                type=m[2+k];
            } else if (auto array=op(type,SpvOpTypeArray,4)) {
                auto stride=strides.find(type);
                if (stride==strides.end() || stride->second!=16) return false;
                offset+=size_t(k)*16;
                type=array[2];
            } else if (auto vector=op(type,SpvOpTypeVector,4)) {
                if (k) return false;
                type=vector[2];
            } else return false;
        }
        return offset+16==vs.cb[3].size;
    }

    bool color(u32 xy) const {
        if (auto shuffle=op(xy,SpvOpVectorShuffle,7)) {
            if (shuffle[3]!=shuffle[4] || shuffle[5]!=0 || shuffle[6]!=1) return false;
            xy=shuffle[3];
        }
        if (auto vector=op(xy,SpvOpCompositeConstruct);vector && vector[0]>>16>=5) {
            auto x=channel(vector[3],0);
            if (!x || channel(vector[4],1)!=x) return false;
            xy=x;
        }
        auto load=op(xy,SpvOpLoad,4);
        auto data=load?op(load[3],SpvOpVariable,4):nullptr;
        if (!data || data[3]!=SpvStorageClassInput || !locations.contains(load[3])) return false;
        const auto k=locations.at(load[3]);
        return (k==4 || k==5) && vs.inputFormat[k]==VK_FORMAT_R32G32_SFLOAT;
    }

    bool reconstructed(u32 id,unsigned depth=0) {
        if (depth>=20 || !used.insert(id).second || id>=ids.size() || !ids[id].word) return false;
        auto p=words.data()+ids[id].word;
        auto opCode=p[0]&65535,n=p[0]>>16;
        if (opCode==SpvOpExtInst && n==6 && p[4]==GLSLstd450Sqrt) {
            auto sub=op(p[5],SpvOpFSub,5);
            auto sat=sub?op(sub[4],SpvOpExtInst,8):nullptr;
            if (!sub || !number(sub[3],1) || !sat || sat[4]!=GLSLstd450FClamp ||
                !number(sat[6],0) || !number(sat[7],1)) return false;
            auto dot=op(sat[5],SpvOpDot,5);
            return dot && dot[3]==dot[4] && color(dot[3]);
        }
        if (opCode==SpvOpCompositeExtract || opCode==SpvOpVectorShuffle)
            return reconstructed(p[3],depth+1);
        bool fma=opCode==SpvOpExtInst && n==8 && p[4]==GLSLstd450Fma;
        if (!fma && opCode!=SpvOpCompositeConstruct && opCode!=SpvOpVectorTimesScalar &&
            opCode!=SpvOpFAdd && opCode!=SpvOpFMul && opCode!=SpvOpFSub) return false;
        for (u32 i=fma?5:3;i<n;++i) if (reconstructed(p[i],depth+1)) return true;
        return false;
    }

    bool controls_normal(u32 flag) {
        if (ids[flag].uses!=1) return false;
        auto normal_type=[&](u32 type) {
            auto vec=op(type,SpvOpTypeVector,4);
            auto scalar=vec && vec[3]==3?op(vec[2],SpvOpTypeFloat,3):nullptr;
            return scalar && scalar[2]==32;
        };
        for (size_t at=ids[flag].word+5;at<words.size();at+=words[at]>>16) {
            auto p=words.data()+at;
            if ((p[0]&65535)==SpvOpSelect && p[3]==flag) {
                used.clear();
                return normal_type(p[1]) && reconstructed(p[4]);
            }
            if ((p[0]&65535)!=SpvOpBranchConditional || p[1]!=flag) continue;
            if (at<3 || words[at-3]!=((3u<<16)|SpvOpSelectionMerge) || words[at-2]!=p[3]) return false;
            const auto yes=ids[p[2]].word,merge=ids[p[3]].word;
            if (yes!=at+(p[0]>>16) || merge<=yes+2 || words[merge-2]!=((2u<<16)|SpvOpBranch) ||
                words[merge-1]!=p[3]) return false;
            for (size_t pos=yes+2;pos<merge;pos+=words[pos]>>16) {
                const auto ins=words[pos]&65535;
                if (ins==SpvOpStore || ins==SpvOpFunctionCall || ins==SpvOpImageWrite ||
                    (ins>=SpvOpAtomicLoad && ins<=SpvOpAtomicXor) || ins==SpvOpLabel) return false;
            }
            // A second merge value would change with the same switch.
            if (merge+9>=words.size()) return false;
            auto phi=words.data()+merge+2;
            if (phi[0]!=((7u<<16)|SpvOpPhi) || !normal_type(phi[1]) || (phi[7]&65535)==SpvOpPhi) return false;
            used.clear();
            if (phi[4]==p[2]) return reconstructed(phi[3]);
            if (phi[6]==p[2]) return reconstructed(phi[5]);
            return false;
        }
        return false;
    }
};
}

std::vector<u32> smooth_normal(std::span<const u32> words,const Interface &vs) {
    if (vs.stage!=VK_SHADER_STAGE_VERTEX_BIT || !vs.position || vs.complexIO || vs.cb.size()<4 ||
        vs.cb[3].indexed || !vs.cb[3].size || vs.cb[3].descriptors!=1) return {};
    NormalGraph graph(vs);
    if (!graph.parse(words,[&](const auto &ins){graph.inspect(ins);},SpvExecutionModelVertex)) return {};
    u32 edit=0,half=0;
    for (auto id:graph.tests) {
        auto p=words.data()+graph.ids[id].word;
        auto k=(p[0]&65535)==SpvOpFOrdGreaterThan?4:3;
        if (!graph.number(p[k],.5f) || !graph.control(p[7-k]) || !graph.controls_normal(id)) continue;
        if (edit) return {};
        edit=graph.ids[id].word;half=p[k];
    }
    if (!edit) return {};
    // Only the enabled variant needs an unconditional comparison. Its
    // original uniform and all other uses of the value remain unchanged.
    Patched patched{std::vector<u32>(words.begin(),words.end()),1};
    patched.words[edit]=(5u<<16)|SpvOpFOrdEqual;
    patched.words[edit+3]=patched.words[edit+4]=half;
    std::string error;
    return validate_fragment(words,std::move(patched),error).words;
}
} // namespace ef
