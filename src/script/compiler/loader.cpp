#include "compiler.h"
#include <algorithm>
#include <fstream>
#include <set>

namespace ef::script {
static File read_file(const fs::path &path, const fs::path &base) {
    File f{lower(utf(path.lexically_relative(base))),path.parent_path()};
    std::ifstream in(path);
    for (string line;std::getline(in,line);) {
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

void Compiler::load(const fs::path &mods) {
    root=fs::absolute(mods).parent_path();
    std::vector<fs::path> files;
    for (auto dir:{root/"Core"/"EFMI",fs::absolute(mods)}) {
        std::error_code ec;
        if (!fs::is_directory(dir,ec)) continue;
        const auto first=files.size();
        for (fs::recursive_directory_iterator it(dir,fs::directory_options::skip_permission_denied),end;it!=end;++it) {
            auto path=it->path();
            auto name=lower(utf(path.filename()));
            if (it->is_symlink() || name.starts_with("disabled") || name.starts_with(".")) {
                it.disable_recursion_pending(); continue;
            }
            if (!it->is_regular_file() || (!name.ends_with(".ini") && !name.ends_with(".vkini"))) continue;
            auto sibling=path;
            if (name.ends_with(".ini") && fs::is_regular_file(sibling.replace_extension(".vkini"),ec)) continue;
            files.push_back(path);
        }
        std::sort(files.begin()+first,files.end());
    }
    // Explicit includes are relative to the referring file. Follow the
    // active bridge list rather than scanning state for disabled Mods.
    std::set<std::wstring> loaded;
    auto include=[&](auto &&self,fs::path path,unsigned depth)->void {
        if (depth>48 || !inside(root,path)) return;
        std::error_code ec;
        if (!fs::is_regular_file(path,ec)) return;
        auto key=path.native();
        std::transform(key.begin(),key.end(),key.begin(),::towlower);
        if (!loaded.insert(key).second) return;
        auto file=read_file(path,root);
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
    for (auto &path:files) include(include,path,0);
    find_compute_inputs();
    for (auto &[hash,v]:program.triggers)
        std::stable_sort(v.begin(),v.end(),[](auto &a,auto &b){return a.priority<b.priority;});
}
} // namespace ef::script
