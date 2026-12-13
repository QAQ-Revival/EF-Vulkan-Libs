#include "compiler.h"
#include "entries.h"
#include <algorithm>
#include <fstream>
#include <set>

namespace ef::script {
static File read_file(const fs::path &path,const fs::path &base,const JoinedEntries &joined) {
    auto logical=path.lexically_relative(base);
    const bool native=lower(utf(path.extension()))==".efvk";
    if (native) logical.replace_extension(".ini");
    File f{lower(utf(logical)),path.parent_path(),{},native};
    auto in=entry_stream(path,joined);
    for (string line;std::getline(*in,line);) {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
        auto comment=line.find(';');
        if (comment!=line.npos && line.find('"')<comment) {
            const auto end=line.find('"',line.find('"')+1);
            if (end!=line.npos && end>comment) comment=line.find(';',end+1);
        }
        line=trim(SV(line).substr(0,comment));
        if (line.empty()) continue;
        if (line.front()=='[' && line.back()==']') {
            f.sections.push_back({lower(trim(SV(line).substr(1,line.size()-2)))});
        } else if (!f.sections.empty()) f.sections.back().lines.emplace_back(std::move(line));
        else if (lower(trim(line.substr(0,line.find('='))))=="namespace") f.ns=lower(trim(line.substr(line.find('=')+1)));
    }
    return f;
}

// Compile into a temporary symbol table before replacing any legacy
// entry. This pass never runs constants, shaders or file-backed resources.
string Compiler::check_native(const fs::path &base,const std::vector<fs::path> &paths,MaterialFeatures features,
                              const JoinedEntries &joined) {
    Program candidate;
    Compiler check(candidate);
    check.root=base;
    for (const auto &path:paths) {
        try {
            auto file=read_file(path,base,joined);
            if (file.sections.empty()) return "empty "+utf(path.filename());
            check.load_file(file);
            if (candidate.stats.features.glow && !features.glow) return "missing glow capability";
            if (candidate.stats.features.cutout && !features.cutout) return "missing cutout capability";
            if (candidate.stats.features.rain && !features.rain) return "missing rain capability";
            if (candidate.stats.features.state && !features.state) return "missing material-state capability";
            if (candidate.stats.features.active && !features.active) return "missing active-material capability";
            if (candidate.stats.features.discard && !features.discard) return "missing discard capability";
            if (candidate.stats.features.skeleton && !features.skeleton) return "missing skeleton capability";
            if (candidate.stats.features.identity && !features.identity) return "missing spatial-identity capability";
            if (candidate.stats.features.identityConfig && !features.identityConfig) return "missing identity-config capability";
            if (candidate.stats.features.identityOnly && !features.identityOnly) return "missing identity-only capability";
            if (candidate.stats.features.shape && !features.shape) return "missing shape-keys capability";
            if (candidate.stats.features.proportions && !features.proportions) return "missing proportions capability";
            if (candidate.stats.features.menu && !features.menu) return "missing menu capability";
            if (candidate.stats.features.menuActions && !features.menuActions) return "missing menu-actions capability";
            if (candidate.stats.features.menuInput && !features.menuInput) return "missing menu-input capability";
            if (candidate.stats.features.menuVisuals && !features.menuVisuals) return "missing menu-visuals capability";
            if (candidate.stats.features.screenOpener && !features.screenOpener) return "missing screen-opener capability";
            if (candidate.stats.features.cameraFade && !features.cameraFade) return "missing camera-fade capability";
            if (candidate.stats.invalid) return "unsupported commands in "+utf(path.filename());
        } catch (const Fault &e) { return utf(path.filename())+": "+e.what; }
    }
    try {check.check_skeletons();} catch (const Fault &e) {return e.what;}
    try {check.check_menu_commands();} catch (const Fault &e) {return e.what;}
    for (const auto &shape:candidate.shapes) {
        if (!candidate.declarations.contains(shape.base)) return "missing shape base";
        for (auto [id,_]:shape.keys)
            if (!candidate.declarations.contains(id)) return "missing shape target";
    }
    return {};
}

// A source that flows from a game SRV through named aliases to a compute
// input can outlive its staging buffer. A copy_desc destination supplies
// an extent hint for retaining uploads. It never selects the source image.
void Compiler::find_compute_inputs() {
    std::unordered_set<Id> compute,game;
    std::unordered_map<Id,std::vector<Id>> aliases;
    std::vector<Id> queue;
    for (auto &t:program.transfers) {
        if (t.description || !t.from.name) continue;
        auto &dst=program.symbols[t.to.name].name;
        auto &src=program.symbols[t.from.name].name;
        if (dst.starts_with("cs-t")) compute.insert(t.from.name);
        if (!dst.starts_with("resource") && !dst.starts_with("pool")) continue;
        if (src.starts_with("ps-t") || src.starts_with("vs-t") || src=="this") {
            if (game.insert(t.to.name).second) queue.push_back(t.to.name);
        } else if (src.starts_with("resource") || src.starts_with("pool")) {
            aliases[t.from.name].push_back(t.to.name);
        }
    }
    for (size_t i=0;i<queue.size();++i) {
        auto it=aliases.find(queue[i]);
        if (it==aliases.end()) continue;
        for (auto id:it->second) if (game.insert(id).second) queue.push_back(id);
    }
    auto literal=[&](Id id) {
        auto &e=program.exprs[id];
        return e.op==Code::Num && e.value>=1 && e.value<=16384?u32(e.value):0u;
    };
    for (const auto &t:program.transfers) {
        if (!t.description || !game.contains(t.from.name) || !compute.contains(t.from.name)) continue;
        auto it=program.declarations.find(t.to.name);
        if (it==program.declarations.end() || !it->second.image) continue;
        const auto width=literal(it->second.width),height=literal(it->second.height);
        if (width && height) program.computeExtents.insert((uint64_t(width)<<32)|height);
    }
}

void Compiler::load(const fs::path &mods,std::stop_token stop) {
    root=fs::absolute(mods).parent_path();
    auto core=scan_entries(root/"Core"/"EFMI",false);
    auto entries=scan_entries(fs::absolute(mods));
    program.stats.fallbackPacks=entries.warnings.size();
    for (auto &warning:entries.warnings) ++program.failures["native fallback "+warning];
    // Explicit includes are relative to the referring file. Follow the
    // active bridge list rather than scanning state for disabled Mods.
    std::set<std::wstring> loaded;
    auto include=[&](auto &&self,fs::path path,unsigned depth)->void {
        if (stop.stop_requested() || depth>48 || !inside(root,path)) return;
        if (depth) {
            const auto extension=lower(utf(path.extension()));
            if (extension==".efvk" || extension==".efpart") return;
        }
        path=entries.select(path);
        std::error_code ec;
        if (!fs::is_regular_file(path,ec)) return;
        auto key=path.native();
        std::transform(key.begin(),key.end(),key.begin(),::towlower);
        if (!loaded.insert(key).second) return;
        auto file=read_file(path,root,entries.joined);
        for (const auto &section:file.sections) {
            if (!section.name.starts_with("include")) continue;
            for (const auto &line:section.lines) {
                auto [k,value]=pair_of(line);
                if (k!="include") continue;
                auto child=asset(root,file.dir,value);
                if (child.empty()) continue;
                auto sibling=child;
                if (lower(utf(child.extension()))==".ini" && fs::is_regular_file(sibling.replace_extension(".vkini"),ec))
                    child=std::move(sibling);
                self(self,std::move(child),depth+1);
            }
        }
        if (depth || path.filename()!="d3dx.ini") load_file(file);
    };
    include(include,root/"d3dx.ini",0);
    for (auto *set:{&core,&entries})
        for (const auto &path:set->files) {
            if (stop.stop_requested()) return;
            include(include,path,0);
        }
    find_compute_inputs();
    find_iterations();
    std::stable_sort(program.predicates.begin(),program.predicates.end(),
        [](const auto &a,const auto &b){return a.name<b.name;});
    for (auto &[hash,v]:program.triggers)
        std::stable_sort(v.begin(),v.end(),[](auto &a,auto &b){return a.priority<b.priority;});
}
} // namespace ef::script
