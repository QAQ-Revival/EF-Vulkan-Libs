#include "compiler.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace ef::script {
void Compiler::load_skeleton(const Section &section) {
    program.stats.features.skeleton=true;
    SkeletonLayout layout;
    bool wide=false;
    struct Correction {u32 component,lod;Id resource;};
    std::vector<Correction> corrections,fills;
    for (const auto &line:section.lines) {
        auto [key,value]=pair_of(line);
        if (key=="identify" && !layout.identification) {
            const auto parts=split(value);
            if (parts.size()!=5 || number(parts[0])<1 || number(parts[2])<1 ||
                number(parts[3])<1 || number(parts[4])<1) throw Fault{"invalid identity settings"};
            auto &config=layout.identification.emplace();
            auto last=parts[1].data()+parts[1].size();
            auto parsed=std::from_chars(parts[1].data(),last,config.cellSize);
            if (parsed.ec!=std::errc{} || parsed.ptr!=last || !(config.cellSize>0) || !std::isfinite(config.cellSize))
                throw Fault{"invalid identity cell size"};
            config.minComponents=u32(number(parts[0]));
            config.radius=u32(number(parts[2]));
            config.expiryFrames=u32(number(parts[3]));
            config.timeoutFrames=u32(number(parts[4]));
            program.stats.features.identity=true;
        } else if (key=="identity_bits" && !wide && value=="64") {
            wide=program.stats.features.wideIdentity=true;
        } else if (key=="identity_component") {
            const auto fields=split(value);
            if (fields.size()!=2) throw Fault{"invalid identity component"};
            const auto id=number(fields[0]),levels=number(fields[1]);
            if (id<0 || size_t(id)>=layout.identityLods.size() || levels<1 || layout.identityLods[id])
                throw Fault{"invalid or duplicate identity component"};
            layout.identityLods[id]=u32(levels);
            program.stats.features.identityComponents=true;
        } else if (key=="bind_correction") {
            const auto fields=split(lower(value));
            if (fields.size()!=3 || number(fields[0])<0 || number(fields[1])<0 ||
                !fields[2].starts_with("resource")) throw Fault{"invalid bind correction"};
            corrections.push_back({u32(number(fields[0])),u32(number(fields[1])),resolve(fields[2])});
            program.stats.features.bindCorrection=true;
        } else if (key=="fill") {
            const auto fields=split(lower(value));
            if (fields.size()!=3 || number(fields[0])<0 || number(fields[1])<0 ||
                !fields[2].starts_with("resource")) throw Fault{"invalid skeleton fill"};
            fills.push_back({u32(number(fields[0])),u32(number(fields[1])),resolve(fields[2])});
            program.stats.features.lodFill=true;
        } else if (key=="weighted") {
            weight_map(layout,value);
        } else if (key=="mesh_scale" && !layout.meshScale) {
            float scale{};
            auto last=value.data()+value.size();
            auto result=std::from_chars(value.data(),last,scale);
            if (result.ec!=std::errc{} || result.ptr!=last || !std::isfinite(scale) || scale<=0)
                throw Fault{"invalid weighted mesh scale"};
            layout.meshScale=scale;
        } else if (key=="component") {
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
    if (!layout.bones || !layout.instances || (layout.parts.empty() && layout.weights.empty()) ||
        uint64_t(layout.bones)*layout.instances>((256ull<<20)/16-1536)/6)
        throw Fault{"invalid skeleton capacity"};
    if ((layout.meshScale && layout.weights.empty()) ||
        (!layout.weights.empty() && (!layout.parts.empty() || layout.identification || !corrections.empty() || !fills.empty())))
        throw Fault{"weighted skeleton requires a separate explicit layout"};
    std::vector<bool> assigned(layout.bones);
    if (wide && (!layout.identification || layout.parts.size()>layout.identityLods.size()))
        throw Fault{"wide identity requires a spatial layout of up to 64 components"};
    if (layout.identification) layout.identification->wide=wide;
    const size_t bits=layout.identification?layout.identification->component_bits():0;
    size_t evidence=std::min(bits,layout.parts.size());
    for (size_t id=0;id<layout.identityLods.size();++id) if (layout.identityLods[id]) {
        if (id>=bits || id<layout.parts.size())
            throw Fault{"identity component requires a free spatial identity bit"};
        ++evidence;
    }
    if (layout.identification) {
        auto &config=*layout.identification;
        config.slots=layout.instances;
        if (config.minComponents>evidence || config.slots>config.slot_limit())
            throw Fault{"unreachable identity threshold or capacity"};
    }
    for (auto &part:layout.parts) {
        if (part.offset>=layout.bones || part.bones>layout.bones-part.offset)
            throw Fault{"component outside skeleton"};
        for (u32 i=part.offset;i<part.offset+part.bones;++i) {
            if (assigned[i]) throw Fault{"overlapping skeleton components"};
            assigned[i]=true;
        }
    }
    for (auto [component,lod,resource]:corrections) {
        if (component>=layout.parts.size()) throw Fault{"unknown correction component"};
        auto &part=layout.parts[component];
        part.corrections.resize(part.maps.size());
        if (lod>=part.maps.size() || part.corrections[lod]) throw Fault{"duplicate or unknown correction LOD"};
        part.corrections[lod]=resource;
    }
    for (auto [component,lod,resource]:fills) {
        if (component>=layout.parts.size()) throw Fault{"unknown fill component"};
        auto &part=layout.parts[component];
        part.fills.resize(part.maps.size());
        if (lod>=part.maps.size() || part.fills[lod]) throw Fault{"duplicate or unknown fill LOD"};
        part.fills[lod]=resource;
    }
    if (!program.skeletons.emplace(resolve(section.name),std::move(layout)).second)
        throw Fault{"duplicate skeleton"};
}

Instruction Compiler::import_skeleton(SV value) {
    auto fields=split(value);
    if (fields.size()<7 || fields.size()>9 || !fields[0].starts_with("nativeskeleton") ||
        std::any_of(fields.begin(),fields.end(),[](auto &f){return f.empty();}))
        throw Fault{"invalid skeleton command"};
    SkeletonImport s;
    s.layout=resolve(fields[0]);
    s.component=expression(fields[1]);s.lod=expression(fields[2]);
    if (fields[3]=="confirmed") {
        s.confirmed=program.stats.features.identityConfirmed=true;
        program.stats.features.identityQuery=true;
    } else if (fields[3]!="auto") s.slot=expression(fields[3]);
    s.instance=expression(fields[4]);
    s.config=address(fields[5]);
    if (!s.config.name) throw Fault{"missing skeleton config"};
    if (fields[6]=="identify") {
        if (s.slot || fields.size()!=7) throw Fault{"identify requires a spatial instance source"};
        s.identityOnly=program.stats.features.identityOnly=true;
    } else if (fields[6]!="constant") {
        s.matrices=address(fields[6]);
        if (!s.matrices.name) throw Fault{"missing rolling matrices"};
    }
    s.scale=expression(fields.size()>=8?fields[7]:"1");
    if (fields.size()==9) {
        s.identityConfig=address(fields[8]);
        if (s.slot || !s.identityConfig.name) throw Fault{"identity config requires a spatial layout and a source"};
        program.stats.features.identityConfig=true;
    }
    program.stats.features.skeleton=true;
    program.imports.push_back(s);
    return {Op::ImportSkeleton,Id(program.imports.size()-1)};
}

Instruction Compiler::identity_query(SV value,bool route) {
    auto fields=split(value);
    if (fields.size()!=(route?5:4) || !fields[0].starts_with("nativeskeleton") ||
        std::any_of(fields.begin(),fields.end(),[](const auto &s){return s.empty();}))
        throw Fault{"invalid identity query"};
    IdentityQuery q;
    q.layout=resolve(fields[0]);
    q.config=address(fields[1]);
    const auto &name=program.symbols[q.config.name].name;
    if ((q.config.index?name!="vs-cb":slot(name,"vs-cb",16)<0) || q.config.offset)
        throw Fault{"expected original VS constant buffer"};
    auto variable=[&](const string &field) {
        if (field.size()<2 || field.front()!='$' || field.find_first_of(" \t[]()+*/=<>!")!=field.npos)
            throw Fault{"expected identity result variable"};
        return resolve(field);
    };
    q.slot=variable(fields[3]);
    if (route) {
        q.record=variable(fields[2]);
        if (q.record==q.slot || !fields[4].starts_with("commandlist"))
            throw Fault{"invalid actor callback"};
        q.callback=resolve(fields[4]);
    } else q.record=expression(fields[2]);
    program.stats.features.identityQuery=true;
    program.identityQueries.push_back(q);
    return {Op::IdentityQuery,Id(program.identityQueries.size()-1)};
}

void Compiler::check_skeletons() const {
    for (const auto &q:program.identityQueries) {
        auto layout=program.skeletons.find(q.layout);
        if (layout==program.skeletons.end() || !layout->second.identification)
            throw Fault{"identity query requires a spatial skeleton"};
        if (program.symbols[q.slot].persist || (q.callback && program.symbols[q.record].persist))
            throw Fault{"persistent identity output"};
        if (q.callback) {
            auto call=program.lists.find(q.callback);
            if (call==program.lists.end() || !call->second.nativeCommand || call->second.custom)
                throw Fault{"missing or ambiguous actor callback"};
        }
    }
    for (const auto &op:program.imports) {
        auto found=program.skeletons.find(op.layout);
        if (found==program.skeletons.end()) throw Fault{"missing skeleton declaration"};
        if (bool(found->second.identification)!=!op.slot) throw Fault{"identity mode does not match skeleton"};
        if (!found->second.weights.empty() && !op.matrices.name)
            throw Fault{"weighted skeleton requires rolling matrices"};
    }
    for (const auto &[_,layout]:program.skeletons) if (!layout.weights.empty()) check_weights(layout);
    for (const auto &[_,layout]:program.skeletons)
        for (const auto &part:layout.parts) for (auto resource:part.corrections) {
            if (!resource) continue;
            auto it=program.declarations.find(resource);
            if (it==program.declarations.end()) throw Fault{"missing bind correction"};
            const auto &d=it->second;
            const bool rows=d.stride && program.exprs[d.stride].op==Code::Num && program.exprs[d.stride].value==16;
            if (!rows || d.image || (d.path.empty() && d.initial.empty())) throw Fault{"expected bind matrix rows"};
            std::error_code ec;
            if (!d.path.empty() && (fs::file_size(d.path,ec)!=uint64_t(part.bones)*64 || ec))
                throw Fault{"invalid bind correction size"};
        }
    for (const auto &[id,layout]:program.skeletons)
        for (const auto &part:layout.parts) for (auto fill:part.fills) {
            if (!fill) continue;
            auto it=program.declarations.find(fill);
            if (it==program.declarations.end()) throw Fault{"missing skeleton fill"};
            const auto &d=it->second;
            auto width=d.fmt=="r16_uint"?2u:d.fmt=="r32_uint"?4u:0u;
            if (d.image || !width || (d.path.empty() && d.initial.empty())) throw Fault{"invalid skeleton fill resource"};
            std::error_code ec;
            if (!d.path.empty() && (fs::file_size(d.path,ec)<uint64_t(part.bones)*width || ec))
                throw Fault{"missing or short skeleton fill"};
        }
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
