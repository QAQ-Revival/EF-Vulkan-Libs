#include "machine.h"
#include <algorithm>

namespace ef::script {
std::optional<u32> Machine::identify(const SkeletonImport &op,const rig::Input &event) {
    const auto id=op.layout;
    const auto &layout=program.skeletons.at(id);
    const auto count=input->instances;
    if (!layout.identification || !count || count>layout.identification->slot_limit() || event.drawIndex>=count ||
        (event.source==rig::Source::Constant && count!=1)) return {};
    if (event.component<layout.parts.size()) {
        if (event.lod>=layout.parts[event.component].maps.size()) return {};
    } else if (!op.identityOnly || event.component>=layout.identityLods.size() ||
               event.lod>=layout.identityLods[event.component]) return {};
    // An inline palette can have its own 64-byte header. Read world positions
    // from the original instance view without changing the palette source.
    const auto separate=op.identityConfig.name?source(op.identityConfig):View{};
    const auto &positions=op.identityConfig.name?separate:event.config;
    if (!positions.data || positions.data->image) return {};
    auto config=positions.read();
    constexpr size_t stride=InstanceWindow::size,position=12*sizeof(float);
    const auto needed=(count-1)*stride+position+3*sizeof(float);
    if (config.size()<needed) return {};
    std::array<rig::Observation,rig::IdentityPool::limit> observations{};
    std::array<rig::Identity,rig::IdentityPool::limit> results{};
    // Use the original root position before any height or pose replacement.
    // The owner is the namespace-qualified layout, never the draw order.
    for (u32 i=0;i<count;++i) {
        auto &value=observations[i];
        value.component=event.component;
        value.owner=id;
        auto &xyz=value.position.emplace();
        copy_mapped(xyz.data(),config.data()+i*stride+position,sizeof(xyz));
    }
    auto [entry,created]=identities.try_emplace(id);
    auto &state=entry->second;
    if (created && !state.pool.reset(*layout.identification)) throw Fault{"invalid identity pool"};
    if (!state.pool.resolve(frameNo,std::span(observations).first(count),
                            std::span(results).first(count),frameScale)) return {};
    // Never emit only the known half of an instanced game draw. A single
    // ambiguous or pending actor leaves the batch on the original path.
    bool complete=true,ambiguous=false;
    for (u32 i=0;i<count;++i) {
        auto &item=results[i];
        if (!item.slot) {
            complete=false;
            if (item.reason==rig::IdentityReason::Ambiguous || item.reason==rig::IdentityReason::OwnerConflict)
                ambiguous=true;
        }
    }
    if (ambiguous) ++program.stats.identityAmbiguous;
    if (!complete) return {};
    // A snapshot contains the whole palette. Clear all recycled slots
    // before the first draw of the batch can pin any old pose.
    for (u32 i=0;i<count;++i) {
        const auto &item=results[i];
        auto &generation=state.generations[*item.slot];
        if (generation && generation!=item.generation) {
            if (auto rig=rigs.find(id);rig!=rigs.end()) rig->second.clear_slot(*item.slot);
            ++program.stats.identityRecycled;
        }
        generation=item.generation;
    }
    return results[event.drawIndex].slot;
}
} // namespace ef::script
