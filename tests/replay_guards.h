#pragma once
#include "replay_game.h"

namespace ttl_test {
template<class Freeze>
void checkDescriptors(const Game &game,const Resources &r,const ttl::ReplayResources &ledger,U index,Freeze &freeze) {
    const auto &set=ledger.sets.at(r.sets[0]);
    CHECK(ttl::ReplayResources::proves(game.graphics,set));
    auto storage=set;
    storage.bindings.at(32).type=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    CHECK(ttl::ReplayResources::proves(game.graphics,storage));
    auto vs=game.graphics.vs;
    auto slot=std::find_if(vs.bindings.begin(),vs.bindings.end(),[](auto &v){return v.binding==32;});
    CHECK(slot!=vs.bindings.end());
    vk::GraphicsPipeline mixed;
    mixed.vs=vs;
    auto writing=*slot;
    writing.readOnly=false;
    mixed.ps.bindings.push_back(writing);
    CHECK(!ttl::ReplayResources::proves(mixed,set));
    mixed.ps={};
    mixed.vs.t.front().readOnly=false;
    CHECK(!ttl::ReplayResources::proves(mixed,set));
    auto altered=ledger;
    altered.storageAlignment=0;
    CHECK(freeze(altered).expired());
    altered=ledger;altered.buffers.at(r.data).frozenStorage=false;
    CHECK(freeze(altered).expired());
    altered=ledger;altered.sets.at(r.sets[0]).bindings.at(32).buffer.range=15;
    CHECK(freeze(altered).expired());
    for (auto binding:{2u,5u}) {
        altered=ledger;++altered.sets.at(r.sets[1+index]).bindings.at(binding).samplerStamp;
        CHECK(freeze(altered).expired());
    }
    altered=ledger;altered.images.erase(r.images.colors.views[4]);
    CHECK(freeze(altered).expired());
    altered=ledger;altered.sets.at(r.sets[1+index]).bindings.at(5).sampler=VK_NULL_HANDLE;
    CHECK(freeze(altered).expired());
    altered=ledger;altered.sets.at(r.sets[1+index]).bindings.at(1).type=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    CHECK(freeze(altered).expired());
    if (index) {
        altered=ledger;altered.sets.at(r.sets[4]).bindings.erase(3);
        CHECK(freeze(altered).expired());
        altered=ledger;altered.images.erase(r.images.colors.views[7]);
        CHECK(freeze(altered).expired());
    }
    // A donor with unknown layout flags must not retain a stale successful mapping.
    vk::GameSet unknown;
    unknown.shape=std::make_shared<vk::SetShape>();
    altered=ledger;
    CHECK(!altered.rememberSet(r.sets[1],r.layout->extended,1,unknown,{},r.pool));
    CHECK(!altered.sets.contains(r.sets[1]));
}

// Exercise the same per-command page and pool provenance path as make_set and
// bind_effect. The fixture's own GPU handles stay RAII-owned by Resources.
template<class Freeze>
std::weak_ptr<const ttl::Replay> fromRecording(vk::Recording &recording,const Resources &r,
                                             const ttl::ReplayResources &ledger,Freeze &freeze) {
    recording.replay=std::make_shared<ttl::ReplayResources>(ledger);
    auto &tracked=*recording.replay;
    tracked.buffers.clear();
    tracked.poolOwner.reset();
    tracked.sets.erase(r.sets[0]); // unchanged base set from the tracked source
    tracked.sets.at(r.sets[4]).owner.reset();
    CHECK(freeze(tracked).expired());
    recording.descriptors.push_back(r.pool);
    auto &page=recording.pages.emplace_back();
    page.buffer=r.data;page.memory=r.memory;page.used=sizeof(ReplayData);
    CHECK(freeze(tracked).expired()); // Streamed storage must have a read-only receipt.
    tracked.storageUploads.emplace(r.data,12*256,16);
    auto detached=tracked;
    CHECK(freeze(detached).expired());
    auto result=freeze(tracked);
    recording.replay.reset();
    return result;
}
}
