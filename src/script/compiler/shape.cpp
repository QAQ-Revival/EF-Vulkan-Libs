#include "compiler.h"

namespace ef::script {
Instruction Compiler::load_shape(SV value) {
    const auto fields=split(value);
    if (fields.size()<4 || fields.size()%2) throw Fault{"invalid shape command"};
    auto resource=[&](const string &name) {
        if (!name.starts_with("resource") || name.find_first_of("[] ")!=name.npos || name.find("->")!=name.npos)
            throw Fault{"expected shape buffer"};
        return resolve(name);
    };
    Shape shape{resource(fields[0]),resource(fields[1])};
    if (shape.base==shape.destination) throw Fault{"shape output aliases its base"};
    for (size_t i=2;i<fields.size();i+=2) {
        auto source=resource(fields[i]);
        if (source==shape.destination || fields[i+1].empty()) throw Fault{"invalid shape target"};
        shape.keys.emplace_back(source,expression(fields[i+1]));
    }
    program.stats.features.shape=true;
    program.shapes.push_back(std::move(shape));
    return {Op::Shape,Id(program.shapes.size()-1)};
}
} // namespace ef::script
