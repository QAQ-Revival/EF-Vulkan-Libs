#include "compiler.h"
#include <algorithm>

namespace ef::script {
void Compiler::load_skeleton(const Section &section) {
    program.stats.features.skeleton=true;
    SkeletonLayout layout;
    for (const auto &line:section.lines) {
        auto [key,value]=pair_of(line);
        if (key=="component") {
            auto fields=split(lower(value));
            if (fields.size()<3 || number(fields[0])<0 || number(fields[1])<=0)
                throw Fault{"invalid skeleton component"};
            auto &part=layout.parts.emplace_back();
            part.offset=u32(number(fields[0]));part.bones=u32(number(fields[1]));
            for (size_t i=2;i<fields.size();++i) {
                if (fields[i]=="identity") part.maps.push_back(none);
                else if (fields[i].starts_with("resource")) part.maps.push_back(resolve(fields[i]));
                else throw Fault{"invalid skeleton remap"};
            }
        } else {
            auto n=number(value);
            if (n<=0) throw Fault{"invalid skeleton size"};
            if (key=="bones" && !layout.bones) layout.bones=u32(n);
            else if (key=="instances" && !layout.instances) layout.instances=u32(n);
            else throw Fault{"invalid skeleton declaration"};
        }
    }
    // The palette holds 512 implicit bones and a pair of 3-row matrices
    // per private bone. These row offsets also travel through float registers.
    if (!layout.bones || !layout.instances || layout.parts.empty() ||
        uint64_t(layout.bones)*layout.instances>((256ull<<20)/16-1536)/6)
        throw Fault{"invalid skeleton capacity"};
    std::vector<bool> assigned(layout.bones);
    for (auto &part:layout.parts) {
        if (part.offset>=layout.bones || part.bones>layout.bones-part.offset)
            throw Fault{"component outside skeleton"};
        for (u32 i=part.offset;i<part.offset+part.bones;++i) {
            if (assigned[i]) throw Fault{"overlapping skeleton components"};
            assigned[i]=true;
        }
    }
    if (!program.skeletons.emplace(resolve(section.name),std::move(layout)).second)
        throw Fault{"duplicate skeleton"};
}

Instruction Compiler::import_skeleton(SV value) {
    auto fields=split(value);
    if ((fields.size()!=7 && fields.size()!=8) || !fields[0].starts_with("nativeskeleton") ||
        std::any_of(fields.begin(),fields.end(),[](auto &f){return f.empty();}))
        throw Fault{"invalid skeleton command"};
    SkeletonImport s;
    s.layout=resolve(fields[0]);
    s.component=expression(fields[1]);s.lod=expression(fields[2]);
    s.slot=expression(fields[3]);s.instance=expression(fields[4]);
    s.config=address(fields[5]);
    if (!s.config.name) throw Fault{"missing skeleton config"};
    if (fields[6]!="constant") {
        s.matrices=address(fields[6]);
        if (!s.matrices.name) throw Fault{"missing rolling matrices"};
    }
    s.scale=expression(fields.size()==8?fields[7]:"1");
    program.stats.features.skeleton=true;
    program.imports.push_back(s);
    return {Op::ImportSkeleton,Id(program.imports.size()-1)};
}

void Compiler::check_skeletons() const {
    for (const auto &op:program.imports)
        if (!program.skeletons.contains(op.layout)) throw Fault{"missing skeleton declaration"};
    for (const auto &[id,layout]:program.skeletons)
        for (const auto &part:layout.parts) for (auto map:part.maps) {
            if (!map) continue;
            auto it=program.declarations.find(map);
            if (it==program.declarations.end()) throw Fault{"missing skeleton remap"};
            const auto &d=it->second;
            auto width=d.fmt=="r8_uint"?1u:d.fmt=="r16_uint"?2u:d.fmt=="r32_uint"?4u:0u;
            if (d.image || !width || (d.path.empty() && d.initial.empty())) throw Fault{"invalid skeleton remap resource"};
            if (!d.path.empty()) {
                std::error_code ec;
                if (fs::file_size(d.path,ec)<uint64_t(part.bones)*width || ec)
                    throw Fault{"missing or short skeleton remap"};
            }
        }
}
} // namespace ef::script
