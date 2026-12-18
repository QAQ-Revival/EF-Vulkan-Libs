#pragma once
#include "kernels.h"
#include "parameter_reads.h"
#include <algorithm>
#include <cstring>
#include <optional>

namespace ef {
struct DispatchInput {std::span<const unsigned char> bytes; u32 packed{}; bool mapped{};};

// Only used for single-output, buffer-only kernels. The initial UAV is an
// input too: a shader can modify just a few fields in a larger record.
class DispatchCache {
public:
    struct Range {u32 begin,length;};
    struct Hit {
        std::span<const unsigned char> bytes;
        std::span<const Range> changed;
    };
private:
    struct Entry {
        VkPipeline pipeline{};
        std::array<u32,3> groups{};
        std::vector<VkDescriptorBufferInfo> inputs;
        std::unique_ptr<unsigned char[]> bytes;
        size_t size{};
        u32 initial{};
        uint64_t age{};
        bool scanned{};
        std::vector<Range> changes;

        // Only scan after an actual hit. The complete initial UAV was
        // compared on lookup, so unchanged blocks can stay in the caller.
        void diff(size_t offset,size_t length) {
            if (scanned) return;
            scanned=true;
            changes.clear();
            const auto before=bytes.get()+offset,after=bytes.get()+size-length;
            constexpr u32 block=256;
            for (u32 pos=0;pos<length;pos+=block) {
                const auto count=std::min(block,u32(length)-pos);
                if (!std::memcmp(before+pos,after+pos,count)) continue;
                if (!changes.empty() && changes.back().begin+changes.back().length==pos)
                    changes.back().length+=count;
                else if (changes.size()<16) changes.push_back({pos,count});
                else {changes={{0,u32(length)}};break;}
            }
        }
    };
    // Budget the working set in bytes. Four large dispatches used to
    // fit, but even five tiny meshes in rotation evicted one another.
    static constexpr size_t budget=8u<<20;
    std::array<Entry,64> entries{};
    size_t allocated{};
    uint64_t serial{};
    Entry *pending{};
    size_t offset{},length{};
    Entry &oldest(bool occupied=false) {
        return *std::min_element(entries.begin(),entries.end(),[=](const Entry &a,const Entry &b) {
            if (occupied && bool(a.pipeline)!=bool(b.pipeline)) return bool(a.pipeline);
            return a.age<b.age;
        });
    }
    void drop(Entry &e) {
        allocated-=e.size;
        e={};
    }
public:
    void invalidate(VkBuffer buffer) {
        for (auto &e:entries) {
            if (!e.pipeline) continue;
            for (const auto &binding:e.inputs) if (binding.buffer==buffer) {
                drop(e);
                break;
            }
        }
    }
    void reset() {
        pending=nullptr;
        for (auto &e:entries) drop(e);
    }
private:
    Entry *match(VkPipeline pipeline,const std::array<u32,3> &groups,
                 const std::vector<VkDescriptorBufferInfo> &bindings,VkBuffer scratch,
                 size_t total,size_t output,const ParameterReads &parameters,auto address) {
        if (pending) {drop(*pending);pending=nullptr;}
        if (total>(1u<<20) || output>=bindings.size() || bindings[output].buffer!=scratch) return {};
        for (auto &b:bindings) if (b.buffer==scratch &&
            (b.offset>total || !b.range || b.range>total-b.offset)) return {};
        offset=bindings[output].offset;length=bindings[output].range;
        // A checksum only narrows the search. Byte comparisons below
        // remain authoritative even on a collision or a partial write.
        const auto initial=crc32c(address(output),length);
        for (auto &e:entries) {
            if (e.pipeline!=pipeline || e.groups!=groups || e.initial!=initial ||
                e.inputs.size()!=bindings.size() || e.size!=total+length) continue;
            bool same=true;
            for (size_t i=0;i<bindings.size();++i) {
                const auto &a=bindings[i],&b=e.inputs[i];
                // Persistent inputs invalidate their entries on overwrite,
                // eviction and reload before a handle can be reused.
                if (a.range!=b.range || a.offset!=b.offset || (a.buffer==scratch?VK_NULL_HANDLE:a.buffer)!=b.buffer ||
                    (!b.buffer && !parameters.equal(i,e.bytes.get()+a.offset,address(i),a.range))) {
                    same=false;break;
                }
            }
            if (!same) continue;
            e.age=++serial;
            return &e;
        }
        auto &slot=oldest();
        const auto size=total+length;
        if (slot.size!=size) {
            drop(slot);
            while (allocated+size>budget) drop(oldest(true));
            slot.bytes=std::make_unique_for_overwrite<unsigned char[]>(size);
            slot.size=size;
            allocated+=size;
        }
        slot.pipeline={};
        slot.scanned=false;
        slot.initial=initial;
        slot.groups=groups;
        slot.inputs=bindings;
        for (size_t i=0;i<slot.inputs.size();++i) {
            auto &b=slot.inputs[i];
            if (b.buffer!=scratch) continue;
            b.buffer={};
            std::memcpy(slot.bytes.get()+b.offset,address(i),b.range);
        }
        pending=&slot;
        return {};
    }
public:
    // A missing optional means the upload layout must be built first.
    // Empty bytes mean a miss with the pre-dispatch bytes already saved.
    std::optional<Hit> direct(VkPipeline pipeline,const std::array<u32,3> &groups,
                const std::vector<VkDescriptorBufferInfo> &bindings,std::span<const DispatchInput> inputs,
                size_t total,size_t output,const ParameterReads &parameters={}) {
        if (bindings.size()!=inputs.size() || output>=bindings.size() || bindings[output].buffer ||
            total>(1u<<20)) return {};
        for (size_t i=0;i<bindings.size();++i) if (!bindings[i].buffer) {
            const auto &source=inputs[i];
            if (source.packed || source.mapped || source.bytes.size()!=bindings[i].range ||
                !bindings[i].range || bindings[i].offset>total || bindings[i].range>total-bindings[i].offset) return {};
        }
        auto *entry=match(pipeline,groups,bindings,VK_NULL_HANDLE,total,output,parameters,
            [&](size_t i){return inputs[i].bytes.data();});
        if (!entry) return Hit{};
        entry->diff(offset,length);
        return Hit{{entry->bytes.get()+total,length},entry->changes};
    }
    bool prepare(VkPipeline pipeline,const std::array<u32,3> &groups,
                 const std::vector<VkDescriptorBufferInfo> &bindings,VkBuffer scratch,
                 unsigned char *mapped,size_t total,size_t output,const ParameterReads &parameters={}) {
        auto hit=match(pipeline,groups,bindings,scratch,total,output,parameters,
            [&](size_t i){return mapped+bindings[i].offset;});
        if (!hit) return false;
        std::memcpy(mapped+offset,hit->bytes.get()+total,length);
        return true;
    }
    void complete(VkPipeline pipeline,const unsigned char *mapped) {
        if (!pending) return;
        std::memcpy(pending->bytes.get()+pending->size-length,mapped+offset,length);
        pending->pipeline=pipeline;
        pending->age=++serial;
        pending=nullptr;
    }
};
}
