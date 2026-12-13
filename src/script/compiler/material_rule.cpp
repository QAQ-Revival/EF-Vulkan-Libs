#include "compiler.h"
#include "dxbc_tokens.h"
#include <algorithm>
#include <set>

namespace ef::script {
namespace {
constexpr SV load="ld_indexable(texture1d)(float,float,float,float)";
constexpr SV info="resinfo_indexable(texture2d)(float,float,float,float)";
using dxbc::Tokens;

struct MaterialProgram {
    SV body,pattern;
    MaterialRule rule;
    std::set<int> inputs;
    std::map<string,int> limits;
    std::map<string,int> roles;
    size_t branches{};
    std::map<string,u32> parameters;

    bool controls() {
        // Establish the register that guards every virtual texture. Allow
        // temporary renaming and arbitrary literal parameter rows.
        string scope;
        for (auto pos=body.find(load);pos!=SV::npos;pos=body.find(load,pos+load.size())) {
            Tokens in{body.substr(pos+load.size())};
            string reg;
            u32 row{},lane{};
            if (!in.temporary(reg)) return false;
            if (in.take(".xyzw,l(")) {
                if (!in.literal(row) || row>=256 || !in.take(",0),t120.xyzw\\n")) return false;
                auto [it,fresh]=parameters.emplace(reg,row);
                if (!fresh && it->second!=row) return false;
                continue;
            }
            if (!scope.empty() || !in.take(".x,l(") || !in.literal(row) || row>=256 ||
                !in.take(",0),t120.") || !in.component(lane) ||
                !in.take(string(3,"xyzw"[lane])+"\\nne"+reg+".x,"+reg+".x,l(0.000000)\\n")) return false;
            scope=reg;
            rule.when=int(4*row+lane);
        }
        if (scope.empty()) return false;
        for (auto pos=body.find(info);pos!=SV::npos;pos=body.find(info,pos+info.size())) {
            Tokens in{body.substr(pos+info.size())};
            string dims,valid;
            u32 slot{},lane{};
            if (!in.temporary(dims) || !(in.take(".xyyy,l(0),t") || in.take(".xyzw,l(0),t")) ||
                !in.literal(slot) || slot>=128 || slot==120 || !in.take(".xyzw\\n") ||
                !inputs.insert(int(slot)).second) return false;
            if (!in.take("and")) continue;
            if (!in.take(dims+".xyzw,"+dims+".xyzw,"+scope+".xxxx\\nadd") || !in.temporary(valid) ||
                !in.take(".") || !in.component(lane) || !in.take(","+dims+".x,"+dims+".y\\n") ||
                !limits.emplace(valid+"."+"xyzw"[lane],int(slot)).second) return false;
        }
        return !limits.empty();
    }

    bool redirects() {
        for (const auto &[flag,slot]:limits) {
            auto tag="if_nz"+flag+"\\n";
            auto pos=body.find(tag);
            if (pos==SV::npos) return false;
            do {
                Tokens in{body.substr(pos+tag.size())};
                if (!in.take("${")) return false;
                auto end=in.text.find("head}");
                if (!end || end==SV::npos) return false;
                string name(in.text.substr(0,end));
                if (pattern.find("(?<"+name+"head>")==SV::npos || pattern.find("(?<"+name+"tail>")==SV::npos ||
                    !in.take(name+"head}t"+std::to_string(slot)+"${"+name+"tail}else\\n${"+name+"}endif\\n") ||
                    !roles.emplace(name,slot).second) return false;
                pos=body.find(tag,pos+tag.size());
            } while (pos!=SV::npos);
        }
        branches=roles.size();
        auto extract=[&](const string &name) {
            auto item=roles.extract(name);
            return item.empty()?-1:item.mapped();
        };
        rule.sources={extract("diffuse"),extract("lightmap"),extract("normalmap")};
        const int other=extract("normalmap2");
        if (rule.sources[0]<0 || (other>=0 && other!=rule.sources[2])) return false;
        rule.discard=extract("discardmap");
        rule.rain=extract("rainmapr");
        if (extract("rainmapg")!=rule.rain || extract("rainmapb")!=rule.rain) return false;
        return roles.empty();
    }

    bool effects() {
        // Only route a mask or emission whose fallback sample uses the
        // same texture as the original unfiltered fetch.
        constexpr SV tap="ld_aoffimmi_indexable(1,1,1)(texture2d)(float,float,float,float)";
        for (auto pos=body.find(tap);pos!=SV::npos;pos=body.find(tap,pos+tap.size())) {
            Tokens in{body.substr(pos+tap.size())};
            string texel,pixel;
            u32 slot{};
            if (!in.temporary(texel) || !in.take(".xyzw,") || !in.temporary(pixel) ||
                !in.take(".xy,t") || !in.literal(slot) || !inputs.contains(int(slot)) ||
                !in.take(".xyzw\\n")) return false;
            const auto fallback="sample_indexable(texture2d)(float,float,float,float)"+texel+
                ".xyzw,";
            if (in.text.find(fallback)==SV::npos ||
                in.text.find(".xy,t"+std::to_string(slot)+".xyzw,s0\\n")==SV::npos) return false;
            if (in.take(load)) {
                string shift;
                if (rule.shadow || rule.glow>=0 || !in.temporary(shift) || !parameters.contains(shift) ||
                    body.find("mulo0.xyz,"+texel+".xyz,"+shift+".w\\n")==SV::npos ||
                    body.find(shift+".x,|")==SV::npos || body.find(","+shift+".y\\n")==SV::npos ||
                    body.find(","+shift+".z\\n")==SV::npos) return false;
                rule.glow=int(slot);rule.shift=int(4*parameters.at(shift));
            } else {
                if (rule.cutout>=0 || !in.take("if_z"+texel+".w\\n"+fallback) ||
                    in.text.find(","+texel+".w,l(1.0)\\n")==SV::npos ||
                    in.text.find("discard_zl(0)\\n")==SV::npos) return false;
                rule.cutout=int(slot);
            }
        }
        for (const auto &[reg,row]:parameters) {
            if (body.find("if_nz"+reg+".x\\n")!=SV::npos) rule.effects=int(4*row);
            if (body.find("if_z"+reg+".w\\n${discard}endif\\n")!=SV::npos) rule.fade=int(4*row+3);
        }
        return inputs.size()==limits.size()+size_t(rule.glow>=0)+size_t(rule.cutout>=0) &&
            ((rule.glow>=0 || rule.cutout>=0)==(rule.effects>=0));
    }
};
}

std::optional<MaterialRule> material_rule(const ShaderRule &source,SV replacement,const Section &instructions) {
    if (source.pattern.find("dcl_resource_texture2d")==SV::npos ||
        source.pattern.find(R"(dcl_output\ho1)")==SV::npos) return {};
    const auto body=dxbc::compact(replacement);
    if (!body.starts_with("${header}")) return {};
    MaterialProgram program{body,source.pattern};
    auto &m=program.rule;
    m.shadow=source.pattern.find(R"(dcl_output\ho4)")!=SV::npos;
    m.converted=true;
    if (!program.controls() || !program.redirects() || !program.effects()) return {};
    if (!material_operations(instructions,m,program.limits.size(),program.branches)) return {};
    if (m.shadow?(m.sources[1]>=0 || m.rain>=0):(m.discard>=0)) return {};
    const auto declared=dxbc::compact(source.declarations);
    Tokens in{declared};
    if (!in.take("dcl_resource_texture1d(float,float,float,float)t120")) return {};
    std::set<int> slots;
    while (!in.text.empty()) {
        int slot{};
        if (!in.take("dcl_resource_texture2d(float,float,float,float)t") ||
            !in.literal(slot) || slot<0 || slot>=128 || slot==120 || !slots.insert(slot).second) return {};
    }
    for (int used:program.inputs) if (!slots.contains(used)) return {};
    return m;
}
} // namespace ef::script
