#include "machine.h"
#include "efmi/shape_key.h"
#include <cmath>

namespace ef::script {
void Machine::apply_shape(Id id) {
    const auto &shape=program.shapes[id];
    auto &last=shapes[id];
    const auto base=view(shape.base);
    if (!base.data || base.data->image || base.data->mapped || base.data->stride!=16)
        throw Fault{"shape source must have a 16-byte stride"};
    bool same=last.output.data && last.output.data->revision==last.revision;
    size_t examined=0;
    auto check=[&](const View &v,float weight) {
        if (examined>=last.sources.size()) same=false;
        if (same) {
            auto &old=last.sources[examined];
            same=old.weight==weight && old.offset==v.offset && old.length==v.length &&
                 old.data.lock()==v.data && old.revision==v.data->revision;
        }
        ++examined;
    };
    check(base,1);
    // Evaluate each expression once. Zero weights never load their files.
    auto &active=last.active;
    active.clear();
    for (auto [source,expr]:shape.keys) {
        const auto weight=eval(expr);
        if (!std::isfinite(weight)) throw Fault{"invalid shape weight"};
        if (weight==0) continue;
        auto &v=view(source);
        if (!v.data || v.data->image || v.data->mapped) throw Fault{"missing shape source"};
        check(v,weight);
        active.emplace_back(source,weight);
    }
    if (same && examined==last.sources.size()) ++program.stats.shapeReuses;
    else {
        auto result=base.copy();
        if (!result.data || !result.size() || result.size()%16) throw Fault{"invalid shape base"};
        for (auto [source,weight]:active) {
            const auto &v=view(source);
            if (v.size()!=base.size() || !apply_shape_key(result,base,v,weight))
                throw Fault{"incompatible shape target"};
        }
        auto save=[&](const View &v,float weight) {
            last.sources.push_back({v.data,v.data->revision,v.offset,v.length,weight});
        };
        last.sources.clear();
        save(base,1);
        for (auto [source,weight]:active) save(view(source),weight);
        last.output=std::move(result);
        last.revision=last.output.data->revision;
        ++program.stats.shapeBuilds;
    }
    auto &dst=view(shape.destination,0,true);
    assign_binding(shape.destination,dst,last.output);
}
} // namespace ef::script
