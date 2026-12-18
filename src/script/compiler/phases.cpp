#include "compiler.h"
#include "post_flow.h"
#include <unordered_set>

namespace ef::script {
namespace {
// A normal run inherits the caller's phase. An explicitly timed run
// invokes both phases at that point. Custom shaders own their entire
// invocation, so their calls are never mirrored into the caller's post.
bool checks(const Instruction &op) {return op.op==Op::Check || op.op==Op::CheckRange;}
bool inherited(const Program &p,const Instruction &op) {
    return op.c==Inherit && (checks(op) ||
        (op.op==Op::Call && p.symbols[op.a].name.starts_with("commandlist")));
}

// Project the existing control flow instead of reparsing expressions or
// duplicating pre-draw side effects. Jump targets can point one past the end.
std::vector<Instruction> project(const Program &p,const List &list,const std::unordered_set<Id> &live) {
    std::vector<Id> offsets(list.code.size()+1);
    std::vector<Instruction> code;
    bool calls=false;
    for (size_t i=0;i<list.code.size();++i) {
        offsets[i]=Id(code.size());
        auto op=list.code[i];
        if (op.op==Op::Branch || op.op==Op::Jump) code.push_back(op);
        else if (inherited(p,op) && live.contains(checks(op)?none:op.a)) {
            op.c=PostOnly;
            code.push_back(op);
            calls=true;
        }
    }
    if (!calls) return {};
    offsets.back()=Id(code.size());
    for (auto &op:code) {
        if (op.op==Op::Branch) op.b=offsets.at(op.b);
        if (op.op==Op::Jump) op.a=offsets.at(op.a);
    }
    prune_post_branches(code);
    if (list.custom) for (auto &op:code) {
        if (op.op==Op::Branch) op.b+=Id(list.code.size());
        if (op.op==Op::Jump) op.a+=Id(list.code.size());
    }
    return code;
}
}

void Compiler::link_phases() {
    // Walk backwards from real post work. Most packs have no such calls.
    // Use the zero key for texture checks whose hash is known only at draw time.
    std::unordered_set<Id> live;
    for (const auto &[id,list]:program.lists)
        if (list.post && program.symbols[id].name.starts_with("commandlist")) live.insert(id);
    for (const auto &[_,rules]:program.triggers)
        for (const auto &t:rules) if (t.post) live.insert(none);
    if (!live.empty()) {
        std::unordered_multimap<Id,Id> callers;
        for (const auto &[id,list]:program.lists) for (const auto &op:list.code) {
            if (op.op==Op::Alias && op.b) callers.emplace(op.b,op.a);
            if (inherited(program,op)) callers.emplace(checks(op)?none:op.a,id);
        }
        for (const auto &[_,rules]:program.triggers)
            for (const auto &t:rules) callers.emplace(t.command,none);
        std::vector<Id> pending(live.begin(),live.end());
        for (size_t i=0;i<pending.size();++i) {
            auto [it,end]=callers.equal_range(pending[i]);
            for (;it!=end;++it) if (live.insert(it->second).second) pending.push_back(it->second);
        }
        for (auto id:pending) {
            auto it=program.lists.find(id);
            if (it==program.lists.end()) continue;
            auto &list=it->second;
            if (list.post || list.inlinePost) continue;
            auto code=project(program,list,live);
            if (code.empty()) continue;
            program.stats.actions+=code.size();
            if (list.custom) list.code.insert(list.code.end(),code.begin(),code.end());
            else {
                list.post=program.intern("#implicitpost"+std::to_string(id));
                auto &after=program.lists[list.post];
                after.code=std::move(code);
                after.nativeCommand=list.nativeCommand;
            }
        }
        for (auto &[_,rules]:program.triggers)
            for (auto &t:rules) t.post=program.lists.at(t.command).post;
    }
    for (auto id:program.constants)
        if (auto post=program.lists.at(id).post) program.afterConstants.push_back(post);
    for (auto id:program.present)
        if (auto post=program.lists.at(id).post) program.post.push_back(post);
}
} // namespace ef::script
