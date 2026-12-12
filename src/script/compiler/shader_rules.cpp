#include "compiler.h"
#include <cstdlib>
#include <sstream>

namespace ef::script {
void Compiler::load_shader_rules(const File &f) {
    for(const auto &group:f.sections) {
        if (!group.name.starts_with("shaderregex") || group.name.find('.')!=string::npos) continue;
        ShaderRule rule;
        rule.name=group.name;
        Section actions{group.name};
        float filter=0;
        bool fragment=false;
        string routing;
        for (const auto &line:group.lines) {
            auto [k,v]=pair_of(line);
            if (k=="shader_model") fragment=lower(v).find("ps_")!=string::npos;
            else if (k=="temps") rule.temporaries=v;
            else if (k=="filter_index") filter=std::strtof(v.c_str(),nullptr);
            else if (k=="vk_material_textures") routing=lower(v);
            else actions.lines.push_back(line);
        }
        if (!fragment) continue;
        if (!routing.empty() && filter) {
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
                program.materials.push_back(m);
            }
        }
        std::map<string,ShaderRule::Step> sections;
        for(const auto &sub:f.sections) {
            if (!sub.name.starts_with(group.name+".")) continue;
            string content;
            for(auto &line:sub.lines) content+=line;
            auto key=sub.name.substr(group.name.size()+1);
            if (key=="pattern") rule.pattern=std::move(content);
            else if (key=="insertdeclarations") rule.declarations=std::move(content);
            else if (key.starts_with("spirvpattern")) {
                if (key.ends_with(".replace")) sections[key.substr(0,key.size()-8)].replace=std::move(content);
                else sections[key].search=std::move(content);
            }
        }
        for(auto &[k,step]:sections) if (!step.search.empty()) rule.steps.emplace_back(std::move(step));
        if (!rule.steps.empty()) program.patches.emplace_back(std::move(rule));
    }
}
} // namespace ef::script
