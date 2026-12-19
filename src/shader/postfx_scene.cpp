#include "postfx_scene.h"
#include "fragment.h"
#include "sample_graph.h"
#include <algorithm>

namespace ef {
namespace {
// LogC EI1000 without its linear segment: log10(max(x*scale + bias,0))*0.244161 + offset.
constexpr u32 logScale=0x40B1C71D,logOffset=0x3EC5A683,logBias=0x3D449774,unit=0x3F800000;

bool contains(std::span<const u32> words,u32 value) {
    return std::find(words.begin()+5,words.end(),value)!=words.end();
}

struct SceneGraph : shader::SampleGraph {
    std::vector<std::vector<u32>> inputs; // ID operands of each result inside a function
    std::vector<char> graded;             // computed from the LogC input
    std::vector<u32> luts;                // images read at graded coordinates
    std::vector<std::pair<u32,u32>> ones; // float constants equal to 1, with their type
    u32 seed{},logc{},seeds{},written{},stores{};

    u32 opcode(u32 id) const {return ids[id].word?words[ids[id].word]&65535:0;}
    bool constant(u32 id) const {
        const auto code=opcode(id);
        return code==SpvOpConstant || code==SpvOpConstantComposite || code==SpvOpConstantNull;
    }
    bool splat(u32 id,u32 bits) const {
        auto c=op(id,SpvOpConstantComposite);
        if (!c || (*c>>16)<4) return false;
        for (u32 i=3;i<(*c>>16);++i) {
            auto k=op(c[i],SpvOpConstant,4);
            if (!k || k[3]!=bits) return false;
        }
        return true;
    }
    // The image variable behind a sampled image operand, else zero.
    u32 variable(u32 sampled) const {
        auto pair=op(sampled,SpvOpSampledImage,5);
        auto load=op(pair?pair[3]:sampled,SpvOpLoad);
        return load?load[3]:0;
    }
    void visit(const spv_parsed_instruction_t &ins) {
        const auto p=ins.words;
        const auto id=ins.result_id;
        if (ins.opcode==SpvOpConstant && ins.num_words==4 && p[3]==unit) ones.emplace_back(p[1],id);
        if (!functions) return;
        if (graded.size()<ids.size()) {graded.resize(ids.size());inputs.resize(ids.size());}
        std::vector<u32> in;
        bool from=false;
        for (const auto &operand:std::span(ins.operands,ins.num_operands)) {
            if (operand.type!=SPV_OPERAND_TYPE_ID) continue;
            in.push_back(p[operand.offset]);
            from|=graded[in.back()]!=0;
        }
        if (id) {graded[id]=from;inputs[id]=std::move(in);}
        switch (ins.opcode) {
        case SpvOpFAdd:
            if (ins.num_words!=5) break;
            for (int first:{3,4}) {
                auto m=op(p[first],SpvOpVectorTimesScalar,5);
                auto k=m?op(m[4],SpvOpConstant,4):nullptr;
                if (!k || k[3]!=logScale || !splat(p[first==3?4:3],logBias)) continue;
                ++seeds;seed=id;logc=m[3];graded[id]=1;
            }
            break;
        case SpvOpImageSampleImplicitLod: case SpvOpImageSampleExplicitLod:
            if (graded[p[4]]) luts.push_back(variable(p[3]));
            break;
        case SpvOpStore:
            if (auto v=op(p[1],SpvOpVariable,4);v && v[3]==SpvStorageClassOutput) {++stores;written=p[2];}
            break;
        default: break;
        }
    }
    // Walking back from the written colour, stop at the LogC input. Any image
    // read other than the LUT shows the scene some other way, as in BW flash.
    bool graded_only(u32 colour,u32 lut) const {
        std::vector<char> seen(ids.size());
        std::vector<u32> stack{colour};
        while (!stack.empty()) {
            const auto id=stack.back();
            stack.pop_back();
            if (id>=ids.size() || seen[id] || id==seed) continue;
            seen[id]=1;
            const auto code=opcode(id);
            if (code>=SpvOpImageSampleImplicitLod && code<=SpvOpImageRead && variable(words[ids[id].word+3])!=lut)
                return false;
            if (id<inputs.size()) stack.insert(stack.end(),inputs[id].begin(),inputs[id].end());
        }
        return true;
    }
};

PostfxScene reject(const char *reason) {return {{},0,0,reason};}

PostfxScene scene(std::span<const u32> words) {
    SceneGraph g;
    if (!g.parse(words,[&](const spv_parsed_instruction_t &ins) {g.visit(ins);})) return reject("parse");
    if (g.seeds!=1) return reject(g.seeds?"logc-ambiguous":"logc-input");
    // A user LUT graded after the internal one has no single LUT to report.
    const auto lut=g.luts.empty()?0:g.luts.front();
    if (!lut || std::any_of(g.luts.begin(),g.luts.end(),[&](u32 v){return v!=lut;}) ||
        g.ids[lut].set==UINT32_MAX || g.ids[lut].binding==UINT32_MAX) return reject("lut");
    if (g.stores!=1) return reject("output");
    // The early black exits are constants. Exactly one incoming value is graded.
    auto value=g.written;
    if (auto phi=g.op(value,SpvOpPhi)) {
        u32 live=0,count=0;
        for (u32 i=3;i+1<(*phi>>16);i+=2) if (!g.constant(phi[i])) {live=phi[i];++count;}
        if (count!=1) return reject("write");
        value=live;
    }
    u32 colour=0,parts=0;
    const auto *construct=g.op(value,SpvOpCompositeConstruct);
    if (construct) {
        parts=(*construct>>16)-3;
        if (parts==2) colour=construct[3];
        for (u32 lane=0;parts==4 && lane<3;++lane) {
            auto e=g.op(construct[3+lane],SpvOpCompositeExtract,5);
            if (!e || (colour && e[3]!=colour)) {colour=0;break;}
            colour=e[3];
        }
    } else if (auto s=g.op(value,SpvOpVectorShuffle,9)) {
        // Lanes below the first vector's size come from it.
        const auto *a=g.ids[s[3]].word?g.words.data()+g.ids[s[3]].word:nullptr;
        auto vec=a?g.op(a[1],SpvOpTypeVector,4):nullptr;
        if (vec && s[5]<vec[3] && s[6]<vec[3] && s[7]<vec[3]) colour=s[3];
        else if (vec && s[5]>=vec[3] && s[6]>=vec[3] && s[7]>=vec[3]) colour=s[4];
    }
    if (!colour || !g.graded[colour]) return reject("write");
    if (!g.graded_only(colour,lut)) return reject("graded");
    if (!construct || (parts!=2 && parts!=4)) return reject("write");
    std::vector<u32> at;
    for (u32 lane=0;parts==4 && lane<3;++lane) {
        const auto e=construct[3+lane];
        if (g.op(e,SpvOpCompositeExtract,5)[4]!=lane || g.ids[e].uses!=1) return reject("write");
        at.push_back(g.ids[e].word+3);
    }
    if (parts==2) at.push_back(g.ids[value].word+3);
    const auto alpha=construct[2+parts];
    const auto type=g.ids[alpha].word?words[g.ids[alpha].word+1]:0;
    const auto one=std::find_if(g.ones.begin(),g.ones.end(),[&](const auto &c){return c.first==type;});
    if (one==g.ones.end()) return reject("one");
    Patched patch{{words.begin(),words.end()},1};
    for (auto i:at) patch.words[i]=g.logc;
    patch.words[g.ids[value].word+2+parts]=one->second;
    std::string error;
    auto checked=validate_fragment(words,std::move(patch),error);
    if (checked.words.empty()) return reject("validate");
    return {std::move(checked.words),g.ids[lut].set,g.ids[lut].binding};
}
}

PostfxScene postfx_scene(std::span<const u32> words) {
    if (!fragment_header(words)) return reject("header");
    if (!contains(words,logScale) || !contains(words,logOffset)) return reject("no-logc");
    try {return scene(words);}
    catch (...) {return reject("parse");}
}
}
