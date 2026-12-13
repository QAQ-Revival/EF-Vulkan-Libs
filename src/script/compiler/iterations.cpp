#include "compiler.h"
#include <algorithm>

namespace ef::script {
namespace {
// A loop may contain only constant-sized dispatches with straight-line
// resource references followed by an explicit clear of each touched slot.
struct Step {
    std::array<Id,128> inputs{};
    Id output{};
    int slot=-1;
    std::array<float,3> groups{};
    bool parse(const Program &p,const List &list) {
        if (!list.custom || list.executions.maximum || list.core || list.graphics || list.textLayout ||
            list.textDraw || list.shader.empty() || list.code.size()>259) return false;
        bool dispatched=false;
        std::array<bool,128> bound{};
        bool written=false;
        for (const auto &i:list.code) {
            if (i.op==Op::Dispatch && !dispatched && output) {
                for (u32 axis=0;axis<3;++axis) {
                    auto &expr=p.exprs[p.args[i.a][axis]];
                    if (expr.op!=Code::Num || !(expr.value>0 && expr.value<=65535)) return false;
                    groups[axis]=expr.value;
                }
                dispatched=true;
                continue;
            }
            if (i.op!=Op::Bind) return false;
            const auto &bind=p.transfers[i.a];
            const auto &src=bind.from,&dst=bind.to;
            if (bind.copy || bind.description || bind.unlessNull || src.index || src.offset || dst.last ||
                dst.index || dst.offset || !dst.name || bool(src.name)==dispatched) return false;
            if (src.name && !p.symbols[src.name].name.starts_with("resource")) return false;
            const auto &key=p.symbols[dst.name].name;
            if (int t=script::slot(key,"cs-t",128);t>=0) {
                if (bound[t]!=dispatched) return false;
                bound[t]=!dispatched;
                if (!dispatched) inputs[t]=src.name;
            } else if (int u=script::slot(key,"cs-u",16);u>=0) {
                if (written!=dispatched || (dispatched && slot!=u)) return false;
                written=!dispatched;
                if (!dispatched) {output=src.name;slot=u;}
            } else return false;
        }
        return dispatched && !written && std::none_of(bound.begin(),bound.end(),[](bool b){return b;});
    }
};

bool match(const Program &p,const List &a,const List &b,Iteration &result) {
    if (a.shader!=b.shader || a.code.size()!=b.code.size()) return false;
    Step first,second;
    if (!first.parse(p,a) || !second.parse(p,b) || first.groups!=second.groups ||
        first.slot!=second.slot || first.output==second.output) return false;
    bool found=false;
    for (u32 i=0;i<first.inputs.size();++i) {
        if (first.inputs[i]==second.inputs[i]) {
            if (first.inputs[i]==first.output || first.inputs[i]==second.output) return false;
            continue;
        }
        if (found || first.inputs[i]!=second.output || second.inputs[i]!=first.output) return false;
        result.input=i;result.output=u32(first.slot);found=true;
    }
    return found;
}
}

void Compiler::find_iterations() {
    for (auto &[_,list]:program.lists) {
        auto &code=list.code;
        for (size_t pos=0;pos+3<code.size();++pos) {
            if (code[pos].op!=Op::Call || code[pos+1].op!=Op::Call || code[pos].a==code[pos+1].a) continue;
            u32 count=2;
            while (count<64 && pos+count<code.size() && code[pos+count].op==Op::Call &&
                   code[pos+count].a==code[pos+(count&1)].a) ++count;
            count&=~1u;
            if (count<4) continue;
            auto a=program.lists.find(code[pos].a),b=program.lists.find(code[pos+1].a);
            Iteration hint{count};
            if (a==program.lists.end() || b==program.lists.end() || !match(program,a->second,b->second,hint)) continue;
            hint.instructions=u32((a->second.code.size()+1)*(count-1));
            program.iterations.push_back(hint);
            // Keep the unmodified calls for interpreters without batch support,
            // conditional jumps into the sequence and runtime alias changes.
            code[pos].b=Id(program.iterations.size());
            pos+=count-1;
        }
    }
}
}
