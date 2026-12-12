#include "compiler.h"
#include <algorithm>

namespace ef::script {
Instruction Compiler::load_proportions(bool head,SV value) {
    auto fields=split(value);
    if ((head?fields.size()!=8:fields.size()!=3 && fields.size()!=4) ||
        std::any_of(fields.begin(),fields.end(),[](auto &s){return s.empty();}) ||
        !fields[0].starts_with("resource") || fields[0].find('[')!=string::npos)
        throw Fault{"invalid proportions command"};
    auto input=[&](const string &field) {
        if (field==fields[0] || !(field.starts_with("resource") || field.starts_with("vs-cb") ||
            field.starts_with("vs-t") || field.starts_with("vb") || field=="skeleton.palette" || field=="skeleton.config"))
            throw Fault{"invalid proportions input"};
        return address(field);
    };
    Proportions op;
    op.output=resolve(fields[0]);
    if (head) {
        op.vertices=input(fields[1]);
        op.field=input(fields[2]);
        op.config=input(fields[3]);
        op.palette=input(fields[4]);
        op.bone=expression(fields[5]);
        op.scale=expression(fields[6]);
        op.weight=expression(fields[7]);
    } else {
        op.config=input(fields[1]);
        op.scale=expression(fields[2]);
        op.count=expression(fields.size()==4?fields[3]:"1");
    }
    program.stats.features.proportions=true;
    program.proportions.push_back(op);
    return {Op::Proportions,Id(program.proportions.size()-1)};
}
} // namespace ef::script
