#include "discard.h"
#include "sample_graph.h"
#include <algorithm>

namespace ef {
namespace {
// The original SampleBias uses cb0[26].x. Its separate material block
// supplies the diffuse multiplier at c6 and the red cutoff at c12.x.
constexpr u32 lodBias=26*16,tintOffset=6*16,redCutoff=12*16;

struct FaceShadow : shader::SampleGraph {
    struct Member {u32 type,index,offset;};
    struct Branch {u32 condition,yes;};
    std::vector<Member> members;
    std::vector<Branch> branches;
    std::unordered_map<u32,u32> locations;
    std::array<u32,5> outputs{};
    std::vector<u32> taps;
    u32 front{},kills{};
    bool unsupported{};

    void inspect(const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        if (ins.opcode==SpvOpDecorate && ins.num_words==4) {
            if (p[2]==SpvDecorationLocation) locations[p[1]]=p[3];
            if (p[2]==SpvDecorationBuiltIn) {
                if (p[3]==SpvBuiltInFrontFacing) front=p[1];
                // LOD variants can make the same red test followed by a
                // screen-space noise discard. DX11 leaves those alone.
                if (p[3]==SpvBuiltInFragCoord) unsupported=true;
            }
        }
        if (ins.opcode==SpvOpMemberDecorate && ins.num_words==5 && p[3]==SpvDecorationOffset)
            members.push_back({p[1],p[2],p[4]});
        if (ins.opcode==SpvOpStore) {
            auto it=locations.find(p[1]);
            if (it!=locations.end() && it->second<outputs.size()) {
                auto &out=outputs[it->second];
                if (out) unsupported=true;
                out=p[2];
            }
        }
        if (ins.opcode>=SpvOpImageSampleImplicitLod && ins.opcode<=SpvOpImageDrefGather &&
            ins.opcode!=SpvOpImageFetch) taps.push_back(ins.result_id);
        if (ins.opcode==SpvOpBranchConditional) branches.push_back({p[1],p[2]});
        if (ins.opcode==SpvOpKill) ++kills;
    }

    // Match DX constant-buffer offsets even when the compiler splits or
    // renumbers the struct members. Return the actual uniform variable.
    u32 block(u32 id,u32 offset,bool alpha=false) const {
        auto load=op(id,SpvOpLoad,4);
        auto path=load?op(load[3],SpvOpAccessChain,alpha?6:5):nullptr;
        if (!path) return 0;
        auto var=op(path[3],SpvOpVariable,4),index=op(path[4],SpvOpConstant,4);
        if (!var || var[3]!=SpvStorageClassUniform || !index) return 0;
        if (alpha) {
            auto lane=op(path[5],SpvOpConstant,4);
            if (!lane || lane[3]!=3) return 0;
        }
        auto pointer=op(var[1],SpvOpTypePointer,4);
        if (pointer) for (auto m:members)
            if (m.type==pointer[3] && m.index==index[3] && m.offset==offset) return path[3];
        return 0;
    }
    u32 rgb(u32 id) const {
        auto v=op(id,SpvOpVectorShuffle,8);
        return v && v[3]==v[4] && v[5]==0 && v[6]==1 && v[7]==2?v[3]:0;
    }
    bool alpha_test(u32 difference,u32 diffuse,u32 material) const {
        auto sub=op(difference,SpvOpFSub,5);
        auto mul=sub?op(sub[3],SpvOpFMul,5):nullptr;
        return mul && channel(mul[3],3)==diffuse && block(mul[4],tintOffset,true)==material &&
               block(sub[4],36)==material;
    }
    int identify(const Interface &stage) const {
        if (unsupported || taps.size()!=3 || !front || !ids[front].uses ||
            std::find(outputs.begin(),outputs.end(),0u)!=outputs.end()) return -1;
        // The material writes the face tag to target 1 and tinted diffuse
        // RGB with unit alpha to target 4. Neither sample order nor binding
        // numbers determine which texture supplies the mask.
        auto tag=op(outputs[1],SpvOpCompositeInsert,6),color=op(outputs[4],SpvOpCompositeInsert,6);
        if (!tag || tag[5]!=3 || !number(tag[3],0.4f) || !color || color[5]!=3 || !number(color[3],1.f)) return -1;
        auto mix=op(color[4],SpvOpVectorShuffle,9);
        if (!mix || mix[5]!=4 || mix[6]!=5 || mix[7]!=6) return -1;
        auto tint=op(mix[4],SpvOpFMul,5);
        if (!tint) return -1;
        auto diffuse=rgb(tint[3]),material=block(rgb(tint[4]),tintOffset);
        if (!material || !op(diffuse,SpvOpImageSampleImplicitLod,7)) return -1;

        u32 mask=0,matched=0;
        for (auto [condition,yes]:branches) {
            auto label=op(yes,SpvOpLabel,2);
            if (!label || label+2==words.data()+words.size() || label[2]!=((1u<<16)|SpvOpKill)) continue;
            ++matched;
            auto lt=op(condition,SpvOpFOrdLessThan,5);
            if (!lt) return -1;
            // Bridge caches can contain an independent FXMap alpha fetch.
            if (number(lt[4],1.f) && op(channel(lt[3],3),SpvOpImageFetch)) continue;
            if (!number(lt[4],0.f)) return -1;
            if (alpha_test(lt[3],diffuse,material)) continue;
            auto sub=op(lt[3],SpvOpFSub,5);
            if (mask || !sub || block(sub[4],redCutoff)!=material ||
                ids[condition].uses!=1 || ids[lt[3]].uses!=1) return -1;
            mask=channel(sub[3],0);
            if (!mask || ids[sub[3]].uses!=1 || ids[mask].uses!=1) return -1;
        }
        if (!mask || matched!=kills) return -1;
        auto target=sample(mask);
        if (!target) return -1;
        auto input=op(target->uv,SpvOpLoad,4);
        if (!input || !locations.contains(input[3]) || locations.at(input[3])!=0) return -1;
        auto source=op(input[3],SpvOpVariable,4),type=op(input[1],SpvOpTypeVector,4);
        if (!source || source[3]!=SpvStorageClassInput || !type || type[3]!=2) return -1;
        auto bias=block(target->bias,lodBias);
        if (!bias || bias==material) return -1;
        for (auto id:taps) {
            auto tap=sample(id);
            if (!tap || tap->uv!=target->uv || tap->bias!=target->bias || tap->sampler!=target->sampler ||
                ids[tap->image].uses!=1 || texture(tap->image,stage)<0) return -1;
        }
        return texture(target->image,stage);
    }
};
}

int discard_texture(std::span<const u32> words,const Interface &stage) {
    if (stage.outputs!=31 || !stage.uv0 || stage.t.size()<3) return -1;
    FaceShadow face;
    if (!face.parse(words,[&](const auto &ins){face.inspect(ins);})) return -1;
    return face.identify(stage);
}
}
