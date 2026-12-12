#include "skeleton.h"
#include "efmi/core_kernels.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace ef::rig {
namespace {
constexpr u32 rowsPerBone=3, rowBytes=16, implicitBones=512;
constexpr u32 implicitRows=implicitBones*rowsPerBone;
constexpr u32 maxRows=256u*1024*1024/rowBytes; // Same buffer limit as the script VM.

// core_dispatch selects CPU implementations by these names. No shader files
// are loaded and no GPU work is submitted.
const std::filesystem::path initialize="MergedSkeleton_BoneDataInitializer.hlsl";
const std::filesystem::path rolling="MergedSkeleton_BoneDataImporter_RollingBuffer.hlsl";
const std::filesystem::path constant="MergedSkeleton_BoneDataImporter_ConstantBuffer.hlsl";

bool prepare(Layout &layout) {
    if (!layout.bones || !layout.slots || layout.components.empty() ||
        uint64_t(layout.bones)*layout.slots>(maxRows-implicitRows)/(2*rowsPerBone)) return false;
    std::vector<bool> assigned(layout.bones);
    for (auto &part:layout.components) {
        if (!part.count || part.offset>=layout.bones || part.count>layout.bones-part.offset ||
            part.remaps.empty()) return false;
        for (u32 i=part.offset;i<part.offset+part.count;++i) {
            if (assigned[i]) return false;
            assigned[i]=true;
        }
        for (auto &view:part.remaps) {
            if (!view.data) {
                // The VM represents an explicit null binding with original=-2.
                if (view.original>=0 || view.offset || view.length) return false;
                view={};
                continue;
            }
            const auto &data=*view.data;
            if (data.image) return false;
            const auto width=data.format=="r8_uint"?1u:data.format=="r16_uint"?2u:
                data.format=="r32_uint"?4u:data.format.empty() && data.stride==2?2u:
                data.format.empty() && data.stride==4?4u:0u;
            if (!width || (data.stride && data.stride!=width)) return false;
            // Snapshot the immutable mapping once. A mapped view must never
            // outlive the draw that supplied it.
            view=view.copy();
            if (!view.data || view.size()/width<part.count) return false;
        }
    }
    return true;
}

struct Borrowed {
    Compute &cs;
    ~Borrowed() {cs.cb[0]={};cs.inputs[0]={};}
};
}

struct Skeleton::State {
    struct Last { uint64_t frame{}; u32 lod=UINT32_MAX; };
    Layout layout;
    std::vector<Last> last;
    Compute cs;
};

Skeleton::Skeleton()=default;
Skeleton::~Skeleton()=default;
Skeleton::Skeleton(Skeleton &&) noexcept=default;
Skeleton &Skeleton::operator=(Skeleton &&) noexcept=default;

bool Skeleton::reset(Layout layout) {
    if (!prepare(layout)) return false;
    auto next=std::make_unique<State>();
    next->last.resize(layout.components.size()*layout.slots);
    const auto rows=implicitRows+2*layout.slots*layout.bones*rowsPerBone;
    auto &cs=next->cs;
    auto data=std::make_shared<Data>();
    data->stride=rowBytes;
    data->bytes=std::make_shared<Bytes>(size_t(rows)*rowBytes);
    data->zeroFrom=0;
    cs.uav[0]={std::move(data)};
    cs.groups={implicitBones/64,1,1};
    if (!core_dispatch(initialize,cs)) return false;
    next->layout=std::move(layout);
    state=std::move(next);
    return true;
}

void Skeleton::clear_slot(u32 slot) {
    if (!state || slot>=state->layout.slots) return;
    auto &view=state->cs.uav[0];
    auto &layout=state->layout;
    const auto bytes=2ull*layout.bones*rowsPerBone*rowBytes;
    const auto begin=implicitRows*rowBytes+slot*bytes;
    auto prior=view.data->zeroFrom;
    auto data=view.write();
    std::fill_n(data.data()+begin,bytes,0);
    view.data->zeroFrom=prior;
    for (size_t i=slot;i<state->last.size();i+=layout.slots) state->last[i]={};
}

Selection Skeleton::update(const Input &in) {
    if (!state) return {Status::Fallback,"no-layout"};
    const auto &layout=state->layout;
    if (!in.slot || *in.slot>=layout.slots) return {Status::Fallback,"unknown-instance"};
    if (in.component>=layout.components.size()) return {Status::Fallback,"unknown-component"};
    const auto &part=layout.components[in.component];
    if (in.lod>=part.remaps.size()) return {Status::Fallback,"unknown-lod"};
    if (!std::isfinite(in.scale)) return {Status::Fallback,"invalid-scale"};
    const bool isRolling=in.source==Source::Rolling;
    if (!isRolling && in.source!=Source::Constant) return {Status::Fallback,"unknown-source"};
    if (!in.config.data || in.config.data->image) return {Status::Fallback,"missing-config"};
    auto config=in.config;
    if (isRolling) {
        if (!in.matrices.data || in.matrices.data->image) return {Status::Fallback,"missing-source"};
        if (in.matrices.data->stride && in.matrices.data->stride!=rowBytes)
            return {Status::Fallback,"source-stride"};
        const auto start=size_t(in.drawIndex)*InstanceWindow::size;
        const auto length=config.size();
        if (start>=length || start>SIZE_MAX-config.offset) return {Status::Fallback,"instance-range"};
        config.offset+=start;
        config.length=std::min(length-start,InstanceWindow::size);
    }
    // Even a reused pose needs a valid config for the per-instance override.
    if (config.size()<(isRolling?22u:3u)*sizeof(u32)) return {Status::Fallback,"config-range"};

    const u32 poseRows=layout.bones*rowsPerBone;
    const u32 base=implicitRows+2*poseRows*(*in.slot);
    auto &last=state->last[size_t(in.component)*layout.slots+*in.slot];
    if (last.frame==in.frame && last.lod<=in.lod)
        return {Status::Reused,{},base,base+poseRows,last.lod};

    // The existing CPU importer checks both sources, all remap indices and
    // both targets before the first write. Never cache a failed upgrade.
    auto &cs=state->cs;
    Borrowed borrowed{cs};
    cs.cb[0]=std::move(config);
    if (isRolling) cs.inputs[0]=in.matrices;
    cs.inputs[1]=part.remaps[in.lod];
    cs.groups={(part.count+63)/64,1,1};
    cs.params[0]=float(part.offset);
    cs.params[1]=float(part.count);
    cs.params[2]=cs.inputs[1].data?1.f:0.f;
    cs.params[3]=in.scale;
    cs.params[4]=isRolling?5.f:0.f;
    cs.params[5]=float(base);
    cs.params[6]=float(poseRows);
    const auto revision=cs.uav[0].data->revision;
    std::string_view reason;
    if (!core_dispatch(isRolling?rolling:constant,cs,nullptr,&reason))
        return {Status::Fallback,reason.empty()?"bone-import":reason};
    // Two implicit (static) rolling offsets do not import either pose.
    if (cs.uav[0].data->revision==revision) return {Status::Fallback,"implicit-poses"};
    last={in.frame,in.lod};
    return {Status::Imported,{},base,base+poseRows,in.lod};
}

View Skeleton::record() const {
    return state?state->cs.uav[0].record():View{};
}
}
