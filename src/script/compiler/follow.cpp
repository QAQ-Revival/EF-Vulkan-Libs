#include "compiler.h"
#include <algorithm>

namespace ef::script {
Instruction Compiler::load_follow(bool anchor,SV value) {
    auto fields=split(value);
    if (fields.size()!=(anchor?3u:7u) ||
        std::any_of(fields.begin(),fields.end(),[](auto &s){return s.empty();}))
        throw Fault{"invalid follow command"};
    auto window=[&](const string &field) {
        if (!field.starts_with("resource") && !field.starts_with("vs-cb")) throw Fault{"invalid follow input"};
        return address(field);
    };
    FollowOp op;
    if (anchor) {
        op.key=expression(fields[0]);
        op.window=window(fields[1]);
        op.scale=expression(fields[2]);
    } else {
        if (!fields[0].starts_with("resource") || fields[0].find('[')!=string::npos)
            throw Fault{"invalid follow output"};
        op.output=resolve(fields[0]);
        op.window=window(fields[1]);
        op.owner=expression(fields[2]);
        op.inner=expression(fields[3]);
        op.outer=expression(fields[4]);
        op.vertical=expression(fields[5]);
        const auto moved=address(fields[6]);
        if (!fields[6].starts_with('$') || moved.index || moved.offset) throw Fault{"invalid follow result"};
        op.moved=moved.name;
    }
    program.stats.features.followScale=true;
    program.follows.push_back(op);
    return {anchor?Op::FollowAnchor:Op::Follow,Id(program.follows.size()-1)};
}
} // namespace ef::script
