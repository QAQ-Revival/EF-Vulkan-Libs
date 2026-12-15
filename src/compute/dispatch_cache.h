#pragma once
#include "kernels.h"
#include "parameter_reads.h"
#include <algorithm>
#include <cstring>

namespace ef {
// Only used for single-output, buffer-only kernels. The initial UAV is an
// input too: a shader can modify just a few fields in a larger record.
class DispatchCache {
    struct Entry {
        VkPipeline pipeline{};
        std::array<u32,3> groups{};
        std::vector<VkDescriptorBufferInfo> inputs;
        std::unique_ptr<unsigned char[]> bytes;
        size_t size{};
        u32 initial{};
        uint64_t age{};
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
    bool prepare(VkPipeline pipeline,const std::array<u32,3> &groups,
                 const std::vector<VkDescriptorBufferInfo> &bindings,VkBuffer scratch,
                 unsigned char *mapped,size_t total,size_t output,const ParameterReads &parameters={}) {
        if (pending) {drop(*pending);pending=nullptr;}
        if (total>(1u<<20) || output>=bindings.size() || bindings[output].buffer!=scratch) return false;
        for (auto &b:bindings) if (b.buffer==scratch &&
            (b.offset>total || !b.range || b.range>total-b.offset)) return false;
        offset=bindings[output].offset;length=bindings[output].range;
        // A checksum only narrows the search. Byte comparisons below
        // remain authoritative even on a collision or a partial write.
        const auto initial=crc32c(mapped+offset,length);
        for (auto &e:entries) {
            if (e.pipeline!=pipeline || e.groups!=groups || e.initial!=initial ||
                e.inputs.size()!=bindings.size() || e.size!=total+length) continue;
            bool same=true;
            for (size_t i=0;i<bindings.size();++i) {
                const auto &a=bindings[i],&b=e.inputs[i];
                // Persistent inputs invalidate their entries on overwrite,
                // eviction and reload before a handle can be reused.
                if (a.range!=b.range || a.offset!=b.offset || (a.buffer==scratch?VK_NULL_HANDLE:a.buffer)!=b.buffer ||
                    (!b.buffer && !parameters.equal(i,e.bytes.get()+a.offset,mapped+a.offset,a.range))) {
                    same=false;break;
                }
            }
            if (!same) continue;
            e.age=++serial;
            std::memcpy(mapped+offset,e.bytes.get()+total,length);
            return true;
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
        slot.initial=initial;
        slot.groups=groups;
        slot.inputs=bindings;
        for (auto &b:slot.inputs) if (b.buffer==scratch) {
            b.buffer={};
            std::memcpy(slot.bytes.get()+b.offset,mapped+b.offset,b.range);
        }
        pending=&slot;
        return false;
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
