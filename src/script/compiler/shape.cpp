#include "compiler.h"

namespace ef::script {
Instruction Compiler::load_shape(SV value,bool sparse) {
    const auto fields=split(value);
    const size_t width=sparse?3:2;
    if (fields.size()<2+width || (fields.size()-2)%width) throw Fault{"invalid shape command"};
    auto resource=[&](const string &name) {
        if (!name.starts_with("resource") || name.find_first_of("[] ")!=name.npos || name.find("->")!=name.npos)
            throw Fault{"expected shape buffer"};
        return resolve(name);
    };
    Shape shape{resource(fields[0]),resource(fields[1])};
    if (shape.base==shape.destination) throw Fault{"shape output aliases its base"};
    for (size_t i=2;i<fields.size();i+=width) {
        auto source=resource(fields[i]);
        auto indices=sparse?resource(fields[i+1]):none;
        const auto &weight=fields[i+width-1];
        if (source==shape.destination || indices==shape.destination || weight.empty()) throw Fault{"invalid shape target"};
        shape.keys.push_back({source,expression(weight),indices});
    }
    if (sparse) program.stats.features.sparseShape=true;
    program.stats.features.shape=true;
    program.shapes.push_back(std::move(shape));
    return {Op::Shape,Id(program.shapes.size()-1)};
}
} // namespace ef::script
