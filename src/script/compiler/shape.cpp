#include "compiler.h"

namespace ef::script {
Instruction Compiler::load_shape(SV value,SV kind) {
    const auto fields=split(value);
    const bool sparse=kind=="shape.sparse",quantized=kind=="shape.quantized";
    const size_t first=quantized?5:2;
    const size_t width=sparse?3:2;
    if (fields.size()<first+width || (fields.size()-first)%width) throw Fault{"invalid shape command"};
    auto resource=[&](const string &name) {
        if (!name.starts_with("resource") || name.find_first_of("[] ")!=name.npos || name.find("->")!=name.npos)
            throw Fault{"expected shape buffer"};
        return resolve(name);
    };
    Shape shape{resource(fields[0]),resource(fields[1])};
    if (shape.base==shape.destination) throw Fault{"shape output aliases its base"};
    if (quantized) {
        auto &batch=shape.quantized.emplace(resource(fields[2]),resource(fields[3]),resource(fields[4]));
        if (batch.config==shape.destination || batch.vertices==shape.destination || batch.offsets==shape.destination)
            throw Fault{"shape output aliases a batch input"};
        std::unordered_set<u32> seen;
        for (size_t i=first;i<fields.size();i+=2) {
            const auto index=number(fields[i]);
            if (index<0 || index>=127*100 || fields[i+1].empty() || !seen.insert(u32(index)).second)
                throw Fault{"invalid or duplicate quantized shape key"};
            batch.weights.emplace_back(u32(index),expression(fields[i+1]));
        }
        program.stats.features.quantizedShape=true;
    } else for (size_t i=first;i<fields.size();i+=width) {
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
