#include "compiler.h"
#include <algorithm>
#include <sstream>

namespace ef::script {
void Compiler::load_routing(const File &file,const Section &actions,float filter,const string &routing) {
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
    if ((!m.shadow && kind!="main") || m.when<0 || m.sources[0]<0) return;
    register_material(file,actions,m);
}

void Compiler::register_material(const File &file,const Section &actions,MaterialRule material) {
    material.before=program.intern("#before"+space+actions.name);
    material.after=program.intern("#after"+space+actions.name);
    compile(material.before,actions,file.dir);
    compile(material.after,actions,file.dir,true);
    // Native draws may read a direct parameter assignment. Never run a
    // legacy callback just to find the value of a user option.
    const auto &code=program.lists.at(material.before).code;
    const auto fade=material.fade>=0?material.fade:
        (file.ns=="rabbitfx" && material.when==param_index("y172")?param_index("w172"):-1);
    if (fade>=0 && !code.empty()) {
        const auto &first=code.front();
        if (first.op==Op::Set && param_index(program.symbols[first.a].name)==fade) {
            const auto &source=program.exprs[first.b];
            if (source.op==Code::Value && program.symbols[source.a].name.starts_with('$'))
                material.fadeSwitch=source.a;
        }
    }
    program.materials.push_back(material);
}

void Compiler::merge_material(const File &file,const Section &actions,MaterialRule m,size_t firstRoute,size_t firstPatch) {
    // Several DX11 shader layouts implement the same virtual material.
    // Register the file's explicit Vulkan route first, then add only the
    // verified roles it does not already contain. Run the callbacks once.
    auto it=std::find_if(program.materials.begin()+firstRoute,program.materials.end(),[&](const auto &old) {
        return old.filter==m.filter && old.shadow==m.shadow;
    });
    if (it==program.materials.end()) register_material(file,actions,m);
    else {
        auto next=*it;
        bool valid=next.when==m.when;
        auto merge=[&](int &dst,int src) {
            if (src<0) return;
            if (dst>=0 && dst!=src) valid=false;
            dst=src;
        };
        for (size_t i=0;i<m.sources.size();++i) merge(next.sources[i],m.sources[i]);
        merge(next.rain,m.rain);merge(next.discard,m.discard);
        merge(next.cutout,m.cutout);merge(next.glow,m.glow);merge(next.shift,m.shift);
        merge(next.effects,m.effects);merge(next.fade,m.fade);
        if (!valid) {
            ++program.stats.unsupportedRegex;
            program.shaderIssues.push_back({actions.name,"conflicting material slots"});
            return;
        }
        if (!next.converted || next.explicitEffects) {
            auto supplied=[&](int slot) {
                if (slot<0) return true;
                auto suffix=" t"+std::to_string(slot);
                return std::any_of(program.patches.begin()+firstPatch,program.patches.end(),[&](const auto &p) {
                    if (p.mask || p.steps.empty()) return false;
                    auto pos=p.declarations.find(suffix);
                    if (pos==string::npos) return false;
                    pos+=suffix.size();
                    return pos==p.declarations.size() || p.declarations[pos]<'0' || p.declarations[pos]>'9';
                });
            };
            next.explicitEffects=supplied(next.glow) && supplied(next.cutout) && (next.glow>=0 || next.cutout>=0);
        }
        next.converted=true;
        *it=next;
    }
    auto &features=program.stats.features;
    features.rain|=m.rain>=0;
    features.discard|=m.discard>=0;
    features.cutout|=m.cutout>=0;
    features.glow|=m.glow>=0;
    ++program.stats.materialRules;
}
} // namespace ef::script
