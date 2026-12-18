#include "compiler.h"

namespace ef::script {
void Compiler::weight_map(SkeletonLayout &layout,string value) {
    const auto fields=split(lower(std::move(value)));
    if ((fields.size()!=3 && fields.size()!=5) || number(fields[0])<0 || number(fields[1])<0)
        throw Fault{"invalid weight table selector"};
    const auto key=std::pair{u32(number(fields[0])),u32(number(fields[1]))};
    SkeletonLayout::Weight table;
    if (fields.size()==3) {
        if (fields[2]!="bind") throw Fault{"expected bind or a weight table"};
    } else {
        if (number(fields[2])<=0 || number(fields[3])<=0 || !fields[4].starts_with("resource"))
            throw Fault{"invalid weight table dimensions or source"};
        table={u32(number(fields[2])),u32(number(fields[3])),resolve(fields[4])};
    }
    if (!layout.weights.emplace(key,table).second) throw Fault{"duplicate weight table"};
    program.stats.features.weightedBones=true;
}

void Compiler::check_weights(const SkeletonLayout &layout) const {
    bool any=false;
    for (const auto &[key,table]:layout.weights) {
        if (!table.resource) continue;
        const auto it=program.declarations.find(table.resource);
        if (it==program.declarations.end()) throw Fault{"missing weight table"};
        const auto &d=it->second;
        if (d.image || d.structured || d.fmt!="r32_float" || d.path.empty() || table.rows>layout.bones)
            throw Fault{"expected an R32_FLOAT weight table file"};
        const uint64_t bytes=uint64_t(table.rows)*(table.columns+1)*sizeof(float);
        std::error_code ec;
        if (bytes>(256ull<<20) || fs::file_size(d.path,ec)!=bytes || ec)
            throw Fault{"invalid weight table size"};
        any=true;
    }
    if (!any) throw Fault{"weighted skeleton needs at least one table"};
}
} // namespace ef::script
