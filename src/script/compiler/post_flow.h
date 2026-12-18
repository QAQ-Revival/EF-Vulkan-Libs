#pragma once
#include "script/program.h"

namespace ef::script {
// A pre-only condition may read a temporary binding or the pose selected
// by the pre commands. Never evaluate it again when both paths reach the
// same post work. Keep guards around an else branch that still has work.
inline void prune_post_branches(std::vector<Instruction> &code,size_t first=0) {
    const auto end=code.size();
    if (end<=first) return;
    std::vector<Id> next(end+1);
    next[end]=Id(end);
    for (size_t i=end;i>first;) {
        const auto &op=code[--i];
        next[i]=Id(i);
        if (op.op==Op::Jump) {
            if (op.a<=i || op.a>end) return;
            next[i]=next[op.a];
        } else if (op.op==Op::Branch) {
            if (op.b<=i || op.b>end) return;
            if (next[i+1]==next[op.b]) next[i]=next[i+1];
        }
    }
    // Reuse the same table for final offsets. Jump targets and fallthrough
    // positions are all forward, so their old values are still available.
    size_t write=first;
    for (size_t i=first;i<end;++i) {
        auto &op=code[i];
        const bool omit=(op.op==Op::Branch && next[i]!=i) || (op.op==Op::Jump && next[i]==next[i+1]);
        next[i]=Id(write);
        if (!omit) code[write++]=op;
    }
    if (write==end) return;
    next[end]=Id(write);
    code.resize(write);
    for (size_t i=first;i<write;++i) {
        auto &op=code[i];
        if (op.op==Op::Jump) op.a=next[op.a];
        if (op.op==Op::Branch) op.b=next[op.b];
    }
}
} // namespace ef::script
