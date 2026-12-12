#include "machine.h"
#include "efmi/core_kernels.h"
#include <cmath>
#include <cstring>

namespace ef::script {
void Machine::import_skeleton(Id command) {
    if (!input) throw Fault{"skeleton outside a draw"};
    const auto &op=program.imports.at(command);
    auto index=[&](Id expr) {
        const float v=eval(expr);
        if (std::signbit(v) || !(v<4294967296.f && std::trunc(v)==v)) throw Fault{"unresolved skeleton selector"};
        return u32(v);
    };
    rig::Input event;
    event.frame=frameNo;
    event.component=index(op.component);
    event.lod=index(op.lod);
    if (op.slot) event.slot=index(op.slot);
    event.drawIndex=index(op.instance);
    event.scale=eval(op.scale);
    event.config=source(op.config);
    event.source=(op.matrices.name || op.identityOnly)?rig::Source::Rolling:rig::Source::Constant;
    if (op.matrices.name) event.matrices=source(op.matrices);

    if (!op.slot) {
        event.slot=identify(op,event);
        if (!event.slot) {
            ++program.stats.identityOriginal;
            throw KeepOriginal{};
        }
    }
    poseSlot=event.slot;
    if (op.identityOnly) {
        // A rigid part can use its actor's outfit without a matrix stream.
        // It must not see the pose of a previous actor in this same draw.
        palette={};poseConfig={};poseSource={};pose={};
        return;
    }
    auto it=rigs.find(op.layout);
    if (it==rigs.end()) {
        auto decl=program.skeletons.find(op.layout);
        if (decl==program.skeletons.end()) throw Fault{"missing skeleton layout"};
        const auto &definition=decl->second;
        rig::Layout layout{definition.bones,definition.instances};
        for (auto &part:definition.parts) {
            rig::Component component{part.offset,part.bones};
            for (auto map:part.maps) {
                auto remap=map?view(map):View{};
                if (map && !remap.data) throw Fault{"unavailable skeleton remap"};
                component.remaps.push_back(std::move(remap));
            }
            layout.components.push_back(std::move(component));
        }
        rig::Skeleton rig;
        if (!rig.reset(std::move(layout))) throw Fault{"invalid skeleton layout"};
        it=rigs.emplace(op.layout,std::move(rig)).first;
    }
    pose=it->second.update(event);
    if (pose.status==rig::Status::Fallback) {
        ++program.stats.skeletonFallbacks;
        throw Fault{"skeleton "+std::string(pose.reason)};
    }
    if (pose.status==rig::Status::Reused) ++program.stats.skeletonReuses;
    else ++program.stats.skeletonImports;
    palette=it->second.record();
    poseConfig={};
    poseSource=event.config.record();
    rollingPose=event.source==rig::Source::Rolling;
    if (rollingPose) {
        const auto offset=size_t(event.drawIndex)*InstanceWindow::size;
        const auto size=poseSource.size();
        if (offset>=size) throw Fault{"native instance range"};
        poseSource.offset+=offset;
        poseSource.length=std::min(size-offset,InstanceWindow::size);
    }
}

View &Machine::skeleton_config() {
    if (poseConfig) return poseConfig;
    // A rolling instance references the shared palette. A constant-buffer
    // instance carries four rows of header and its current pose inline.
    const auto rows=pose.historyRow-pose.currentRow;
    const auto size=rollingPose?InstanceWindow::size:(size_t(rows)+4)*16;
    if (size>65536) throw Fault{"skeleton exceeds constant buffer"};
    auto data=std::make_shared<Data>();
    data->stride=16;
    data->bytes=std::make_shared<Bytes>(size);
    if (!rollingPose) {
        auto values=palette.read();
        if (values.size()<size_t(pose.historyRow)*16) throw Fault{"short native palette"};
        std::memcpy(data->bytes->data()+64,values.data()+size_t(pose.currentRow)*16,rows*16);
    }
    Compute compute;
    compute.cb[0]=poseSource;
    compute.uav[0]={std::move(data)};
    compute.groups={1,1,1};
    // Rolling source offsets point three rows before the first matrix.
    compute.params[0]=float(pose.currentRow-3);
    compute.params[3]=float(rows);
    static const fs::path rolling=L"MergedSkeleton_InstanceConfigOverrider_RollingBuffer.hlsl";
    static const fs::path constant=L"MergedSkeleton_InstanceConfigOverrider_ConstantBuffer.hlsl";
    if (!core_dispatch(rollingPose?rolling:constant,compute)) throw Fault{"invalid native instance config"};
    poseConfig=std::move(compute.uav[0]);
    return poseConfig;
}
} // namespace ef::script
