#include "machine.h"
#include <algorithm>
#include <cstring>

namespace ef::script {
// Resolve bracketed pipeline operands at execution time. Pool indices
// retain their own allocation, wrapping and expiration rules.
Id Machine::indexed_slot(Id id,Id index) {
    if (!index) return id;
    const auto &name=program.symbols[id].name;
    unsigned limit;
    if (name=="ps-t" || name=="vs-t" || name=="cs-t" || name=="gs-t") limit=128;
    else if (name=="vb" || name=="vs-cb" || name=="ps-cb" || name=="cs-cb" || name=="cs-u") limit=16;
    else if (name=="o") limit=8;
    else return id;
    auto value=eval(index);
    if (!(value>=0 && value<limit)) return none;
    return program.intern(name+std::to_string(unsigned(value)));
}

View &Machine::view(Id id,Id index,bool assign) {
    id=target(id);
    const auto &name=program.symbols[id].name;
    if (!id) return program.symbols[0].resource;
    if (name=="skeleton.palette") {
        if (assign || !input || !palette) throw Fault{"missing native palette"};
        return palette;
    }
    if (name=="skeleton.config") {
        if (assign || !input || !palette) throw Fault{"missing native instance"};
        return skeleton_config();
    }
    if (name.starts_with(materialPrefix)) {
        if (assign || !input) throw Fault{"invalid material read"};
        if (!native) native.emplace();
        return native->texture(SV(name).substr(materialPrefix.size()));
    }
    if (index) {
        auto resolved=indexed_slot(id,index);
        if (resolved!=id) return view(resolved,0,assign);
        return pool_item(id,pool_index(id,eval(index),assign));
    }
    if (name.starts_with("resource")) {
        if (!program.symbols[id].assigned) init_view(id);
        return program.symbols[id].resource;
    }
    if (name=="this" && checkedTexture.id) {
        if (checkedTexture.element) return pool_item(checkedTexture.id,*checkedTexture.element);
        return view(checkedTexture.id,0,assign);
    }
    if (name.starts_with("cs-")) {
        computeTouched=true;
        if (auto i=slot(name,"cs-t",128);i>=0) return cs.inputs[i];
        if (auto i=slot(name,"cs-u",16);i>=0) return cs.uav[i];
        if (auto i=slot(name,"cs-cb",16);i>=0) return cs.cb[i];
    }
    View *result=nullptr;
    if (name=="ib") result=&slots.ib;
    else if (auto i=slot(name,"vb",16);i>=0) result=&slots.vb[i];
    else if (auto i=slot(name,"vs-cb",16);i>=0) result=&slots.vsCB[i];
    else if (auto i=slot(name,"ps-cb",16);i>=0) result=&slots.psCB[i];
    else if (auto i=slot(name,"vs-t",128);i>=0) result=&slots.vs[i];
    else if (auto i=slot(name,"ps-t",128);i>=0) result=&slots.ps[i];
    else if (name=="od") result=&targets[8];
    else if (auto i=slot(name,"o",8);i>=0) result=&targets[i];
    if (!result) return program.symbols[id].resource;
    if (result->original==-1 && !result->data) {
        if (input && input->resolve) *result=input->resolve(name);
        if (!*result) result->original=-2;
    }
    return *result;
}
View Machine::original_view(const Address &a) {
    auto v=view(a.name,a.index);
    if (v.data && v.data->image)
        for (const auto &copy:imageCopies) if (copy.missing && copy.target==v.data) return {};
    return v;
}

bool Machine::select_region(View &v,const Address &a,bool copying) {
    if (!a.offset || !v || (v.data && v.data->image)) return true;
    const auto offset=eval(a.offset),count=eval(a.length);
    if (!(offset>=0 && offset<4294967296.f && count>=1 && count<=4294967296.f)) return false;
    const auto pos=size_t(offset),size=size_t(count);
    const auto available=v.size();
    if (!size || pos<v.offset || pos-v.offset>=available) return false;
    const auto length=std::min<size_t>(size,available-(pos-v.offset));
    if (copying && v.data && v.data->structured && v.data->stride &&
        (pos%v.data->stride || length%v.data->stride)) return false;
    v.length=length;
    v.offset=pos;
    return true;
}

View Machine::source(const Address &a) {
    auto v=original_view(a);
    return select_region(v,a,false)?v:View{};
}

void Machine::bind(const Transfer &transfer) {
    if (transfer.to.last) return bind_range(transfer);
    auto value=original_view(transfer.from);
    const bool copying=transfer.copy || transfer.description;
    if (!select_region(value,transfer.from,copying)) {
        // An invalid buffer copy leaves the previous destination intact.
        // This differs from explicitly clearing a binding with a null source.
        if (copying) return;
        value={};
    }
    assign(transfer,std::move(value));
}

void Machine::assign(const Transfer &transfer,View value,std::optional<int> element) {
    auto to=transfer.to;
    if (!value && transfer.unlessNull) return;
    if (checkedTexture.id && program.symbols[to.name].name=="this") {
        to.name=checkedTexture.id;
        if (checkedTexture.element) element=write_element(to.name,*checkedTexture.element,false);
    }
    // Resource assignments share the destination's budget across commands.
    // Clearing a binding or skipping a missing source never consumes a copy.
    if (value && !program.copyLimits.empty()) {
        auto limit=program.copyLimits.find(target(to.name));
        if (limit!=program.copyLimits.end() && !limit->second.acquire(frameNo)) return;
    }
    if (transfer.description && value.data) {
        auto d=std::make_shared<Data>();
        auto &src=*value.data;
        src.dimensions();
        d->width=src.width;d->height=src.height;d->image=src.image;
        d->stride=src.stride;d->sourceStride=src.sourceStride?src.sourceStride:src.stride;
        d->structured=src.structured;
        d->format=src.format;d->mips=src.mips;
        auto decl=program.declarations.find(target(to.name));
        if (decl!=program.declarations.end()) {
            if (d->image) texture_desc(*d,decl->second);
            if (decl->second.structured || !decl->second.fmt.empty()) d->structured=decl->second.structured;
            if (!decl->second.fmt.empty()) d->format=decl->second.fmt;
            if (decl->second.stride) d->stride=positive(eval(decl->second.stride));
        }
        if (!d->image) {
            auto size=value.size();
            if (!size || size>256ull*1024*1024) throw Fault{"copy_desc bounds"};
            d->bytes=std::make_shared<Bytes>(size);
            d->zeroFrom=0;
        }
        if (out && d->image && src.gamePixels) imageCopies.push_back({value.data,d});
        value=View{std::move(d)};
    }
    if (!value && transfer.from.name && (program.symbols[to.name].name=="ib" ||
        program.symbols[to.name].name.starts_with("vb")) && program.symbols[transfer.from.name].name.starts_with("resource") &&
        !program.declarations.contains(transfer.from.name)) throw Fault{"unknown geometry resource"};
    View &dst=element?pool_item(to.name,*element):view(to.name,to.index,true);
    if (&dst==&program.symbols[none].resource) return;
    // REF aliases storage, but each declared resource may have its
    // own interpretation of those bytes, including a sampled sRGB view
    // or a differently formatted texel buffer over the same window.
    if (value.data && (value.data->image || (!transfer.copy && (value.data->texelViewSerial ||
        program.symbols[to.name].name.starts_with("resource") || program.symbols[to.name].name.starts_with("pool"))))) {
        auto it=program.declarations.find(target(to.name));
        if (it!=program.declarations.end() && it->second.viewFormat)
            value.viewFormat=it->second.viewFormat;
    }
    if (transfer.copy && value) {
        value=value.copy();
        if (!value) throw Fault{"unreadable copy"};
        auto it=program.declarations.find(target(to.name));
        if (it!=program.declarations.end()) {
            if (it->second.structured || !it->second.fmt.empty()) value.data->structured=it->second.structured;
            if (!it->second.fmt.empty()) value.data->format=it->second.fmt;
            if (it->second.stride) value.data->stride=positive(eval(it->second.stride));
        }
    }
    if (to.offset) {
        size_t start=positive(eval(to.offset)), count=positive(eval(to.length));
        const auto src=value.read();
        if (!dst.data || dst.data->mapped || start>dst.size() || count>dst.size()-start || count>src.size()) throw Fault{"copy range"};
        auto bytes=dst.write();
        if (bytes.size()<start+count) throw Fault{"copy destination"};
        memmove(bytes.data()+start,src.data(),count);
    } else {
        if (!value) value.original=-2;
        if (element || to.index) dst=std::move(value);
        else assign_binding(to.name,dst,std::move(value));
    }
}
void Machine::assign_binding(Id id,View &dst,View value) {
    if (out) {
        auto &s=program.symbols[target(id)];
        if (&s.resource==&dst && !s.savedBinding) {
            savedBindings.push_back({&s,std::move(dst),s.assigned});
            s.savedBinding=true;
        }
    }
    dst=std::move(value);
    if (program.symbols[id].name.starts_with("resource")) program.symbols[id].assigned=true;
}
} // namespace ef::script
