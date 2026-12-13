#include "compiler.h"
#include <cstdlib>
#include <sstream>
#include <cmath>
#include <algorithm>
#include <charconv>

namespace ef::script {
namespace {
// Match a scalar multiply with a positive decimal literal prefix. Require
// a full instruction pattern. A literal alone could belong to another op.
std::optional<ShaderPredicate::Factor> product_interval(SV text) {
    constexpr SV start=R"rx(\n\h*mul(?:_sat)?\hr\d+\.[xyzw],\hr\d+\.[xyzw],\hl\()rx";
    constexpr SV end=R"rx(\d*\)\n)rx";
    if (!text.starts_with(start) || !text.ends_with(end) || text.size()<=start.size()+end.size()) return {};
    text.remove_prefix(start.size());
    text.remove_suffix(end.size());
    auto dot=text.find(R"(\.)");
    if (dot==text.npos || !dot || dot+2>=text.size() || text.size()>11) return {};
    double number=0,scale=1;
    for (size_t i=0;i<text.size();++i) {
        if (i==dot) {++i;continue;}
        if (text[i]<'0' || text[i]>'9') return {};
        number=number*10+text[i]-'0';
        if (i>dot) scale*=10;
    }
    ShaderPredicate::Factor interval{float(number/scale),float((number+1)/scale)};
    if (interval.begin>=interval.end) return {};
    return interval;
}
constexpr SV copyPattern=R"rx(^ps_5_0\n(?:dcl_globalFlags[^\n]*\n)?dcl_constantbuffer CB0\[\d+\], immediateIndexed\ndcl_sampler s0, mode_default\ndcl_resource_texture2d \(float,float,float,float\) t0\ndcl_input_ps linear v1\.xy\ndcl_output o0\.xyzw\nsample_l_indexable\(texture2d\)\(float,float,float,float\) o0\.xyzw, v1\.xyxx, t0\.xyzw, s0, cb0\[\d+\]\.[xyzw]\nret\b)rx";

// A common DXBC predicate searches the first direct UV sample in a
// channel range, then checks its width and texture register. Parse both
// parts together. No register number or section name identifies a Mod.
std::optional<SampleCondition> sample_condition(SV s) {
    constexpr SV sample=R"rx(\h*sample\w*\(texture2d\)\((?:float,?){4}\)\h[ro]\d+\.[xyzw]{)rx";
    constexpr SV uv=R"rx(},\hv\d+\.\w+,\ht)rx";
    constexpr SV slots=R"rx((?:\d|1\d|2[0-3]))rx";
    auto consume=[&](SV prefix) {
        if (!s.starts_with(prefix)) return false;
        s.remove_prefix(prefix.size());
        return true;
    };
    auto width=[&](unsigned &low,unsigned &high) {
        if (!consume(sample) || s.size()<3 || s[1]!=',') return false;
        low=s[0]-'0';high=s[2]-'0';
        s.remove_prefix(3);
        return low>=1 && low<=high && high<=4 && consume(uv);
    };
    SampleCondition c;
    if (!consume(R"rx(\A(?:(?!)rx") || !width(c.firstMin,c.firstMax) || !consume(slots) ||
        !consume(R"rx(\.)[^\n]*\n)*?)rx") || !width(c.channelsMin,c.channelsMax) ||
        c.channelsMin<c.firstMin || c.channelsMax>c.firstMax) return {};
    if (!consume(slots)) {
        auto result=std::from_chars(s.data(),s.data()+s.size(),c.slot);
        if (result.ec!=std::errc{} || c.slot<0 || c.slot>=24) return {};
        s.remove_prefix(size_t(result.ptr-s.data()));
    }
    if (s!=R"(\.)") return {};
    return c;
}
}
void Compiler::load_shader_rules(const File &f) {
    for(const auto &group:f.sections) {
        if (!group.name.starts_with("shaderregex") || group.name.find('.')!=string::npos) continue;
        ShaderRule rule;
        rule.name=group.name;
        Section actions{group.name};
        float filter=0;
        bool vertex=false,fragment=false,hasFilter=false;
        string routing;
        for (const auto &line:group.lines) {
            auto [k,v]=pair_of(line);
            if (k=="shader_model") {
                auto stages=lower(v);
                vertex=stages.find("vs_")!=string::npos;
                fragment=stages.find("ps_")!=string::npos;
            }
            else if (k=="temps") rule.temporaries=v;
            else if (k=="filter_index") {
                char *end{};
                filter=std::strtof(v.c_str(),&end);
                hasFilter=end!=v.c_str() && !*end && std::isfinite(filter);
            }
            else if (k=="vk_material_textures") routing=lower(v);
            else actions.lines.push_back(line);
        }
        if (!vertex && !fragment) continue;
        auto unsupported=[&](const char *reason) {
            ++program.stats.unsupportedRegex;
            program.shaderIssues.push_back({group.name,reason});
        };
        if (fragment && !routing.empty() && filter && hasFilter) {
            std::istringstream tokens(routing);
            string kind;
            tokens>>kind;
            MaterialRule m;
            m.filter=filter;m.shadow=kind=="shadow";
            for (string item;tokens>>item;) {
                auto [role,value]=pair_of(item);
                if (role=="when") {m.when=param_index(value);continue;}
                if (!value.starts_with("t")) continue;
                const auto index=number(SV(value).substr(1));
                if (index<0 || index>=128) continue;
                if (role=="diffuse") m.sources[0]=index;
                else if (role=="lightmap") m.sources[1]=index;
                else if (role=="normalmap") m.sources[2]=index;
            }
            if ((m.shadow || kind=="main") && m.when>=0 && m.sources[0]>=0) {
                m.before=program.intern("#before"+space+group.name);
                m.after=program.intern("#after"+space+group.name);
                compile(m.before,actions,f.dir);compile(m.after,actions,f.dir,true);
                // Reuse the legacy switch only for its direct, unconditional
                // binding. Never replay the texture hooks on a native draw.
                const auto &code=program.lists.at(m.before).code;
                if (f.ns=="rabbitfx" && m.when==param_index("y172") && !code.empty()) {
                    const auto &first=code.front();
                    if (first.op==Op::Set && program.symbols[first.a].name=="w172") {
                        const auto &source=program.exprs[first.b];
                        if (source.op==Code::Value && program.symbols[source.a].name.starts_with('$'))
                            m.fadeSwitch=source.a;
                    }
                }
                program.materials.push_back(m);
            }
        }
        std::map<string,ShaderRule::Step> sections;
        std::map<string,string> patterns;
        string replacement;
        unsigned replacements=0;
        bool rewrite=false;
        for(const auto &sub:f.sections) {
            if (!sub.name.starts_with(group.name+".")) continue;
            string content;
            for(auto &line:sub.lines) content+=line;
            auto key=sub.name.substr(group.name.size()+1);
            if (key.starts_with("pattern")) {
                if (key.ends_with(".replace")) {
                    ++replacements;
                    rewrite=true;
                    if (key=="pattern.replace") replacement=std::move(content);
                }
                else {
                    if (key=="pattern") rule.pattern=content;
                    patterns[key]=std::move(content);
                }
            }
            else if (key=="insertdeclarations") rule.declarations=std::move(content);
            else if (key.starts_with("spirvpattern")) {
                if (key.ends_with(".replace")) sections[key.substr(0,key.size()-8)].replace=std::move(content);
                else sections[key].search=std::move(content);
            }
        }
        for(auto &[k,step]:sections) if (!step.search.empty()) rule.steps.emplace_back(std::move(step));
        if (!rule.steps.empty() && fragment) {
            program.patches.emplace_back(std::move(rule));
            continue;
        }
        if (!routing.empty()) continue;
        if (fragment && !vertex && !hasFilter && actions.lines.empty() && sections.empty() &&
            patterns.size()==1 && replacements==1 && !replacement.empty()) {
            rule.mask=mask_rule(rule,replacement);
            if (rule.mask) {
                ++program.stats.maskRules;
                program.patches.emplace_back(std::move(rule));
                continue;
            }
        }
        std::optional<FadeRule> fade;
        if (fragment && !vertex && sections.empty() && patterns.size()==1 && replacements==1)
            fade=fade_rule(rule,replacement);
        // A DXBC replacement cannot be applied as a command-only filter.
        // Restrict the declaration matcher to information we can reflect.
        if (!fade && (rewrite || !rule.declarations.empty() || !sections.empty())) {
            unsupported(!sections.empty()?"SPIR-V stage or pattern":rewrite?"DXBC replacement":"DXBC declarations");
            continue;
        }
        ShaderPredicate predicate;
        if (fade) {
            predicate.fade=fade;
            ++program.stats.fadeRules;
            patterns.clear();
            rewrite=false;
        }
        predicate.name=group.name;
        predicate.vertex=vertex;predicate.pixel=fragment;
        if (hasFilter) predicate.filter=filter;
        for (auto &[key,pattern]:patterns) {
            if (vertex && !fragment && !predicate.factor) if (auto range=product_interval(pattern)) {
                predicate.factor=range;
                continue;
            }
            if (fragment && !vertex && pattern==copyPattern) {
                predicate.lodCopy=true;
                // TTL composites outside the copy pass. Never execute its
                // render-target commands against the active depth output.
                predicate.compositePoint=f.ns=="efmittl" && group.name=="shaderregexefmittldepthcopy";
                continue;
            }
            if (vertex && !fragment && !predicate.signature) if (auto signature=vertex_signature(pattern)) {
                predicate.signature=std::move(signature);
                continue;
            }
            if (fragment && !vertex) if (auto sample=sample_condition(pattern)) {
                predicate.samples.push_back(*sample);
                continue;
            }
            if (pattern.empty() || pattern.find("dcl_")==string::npos ||
                pattern.find("sample")!=string::npos || pattern.find("dcl_input")!=string::npos ||
                pattern.find("dcl_temps")!=string::npos) {rewrite=true;break;}
            predicate.patterns.emplace_back(std::move(pattern));
        }
        if (rewrite) {unsupported("DXBC predicate");continue;}
        if (!fade && actions.lines.empty() && !hasFilter) continue;
        // The indexed entry point already performs the global IB check.
        if (!fade && !hasFilter && patterns.empty() && std::all_of(actions.lines.begin(),actions.lines.end(),[](const auto &line) {
            auto [k,v]=pair_of(line);
            return k.starts_with("if ") || k.starts_with("elif ") || k=="else" || k=="endif" ||
                   (k=="checktextureoverride" && lower(v)=="ib");
        })) continue;
        if (!actions.lines.empty() && !predicate.compositePoint) {
            auto tag=std::to_string(program.predicates.size());
            predicate.commands.before=program.intern("#shader-pre"+tag);
            predicate.commands.after=program.intern("#shader-post"+tag);
            compile(predicate.commands.before,actions,f.dir);
            compile(predicate.commands.after,actions,f.dir,true);
        }
        program.predicates.emplace_back(std::move(predicate));
        ++program.stats.shaderPredicates;
    }
}
} // namespace ef::script
