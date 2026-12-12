#pragma once
#include "kernels.h"
#include <cstring>

namespace ef {
// Only used for single-output, buffer-only kernels. The initial UAV is an
// input too: a shader can modify just a few fields in a larger record.
class DispatchCache {
    struct Entry {
        VkPipeline pipeline{};
        std::array<u32,3> groups{};
        std::vector<VkDescriptorBufferInfo> inputs;
        Bytes bytes,result;
        uint64_t age{};
    };
    std::array<Entry,4> entries{};
    uint64_t serial{};
    Entry *pending{};
    size_t offset{},length{};
public:
    void invalidate(VkBuffer buffer) {
        for (auto &e:entries) {
            if (!e.pipeline) continue;
            for (const auto &binding:e.inputs) if (binding.buffer==buffer) {
                e.pipeline={};
                break;
            }
        }
    }
    void reset() {
        pending=nullptr;
        for (auto &e:entries) e.pipeline={};
    }
    bool prepare(VkPipeline pipeline,const std::array<u32,3> &groups,
                 const std::vector<VkDescriptorBufferInfo> &bindings,VkBuffer scratch,
                 unsigned char *mapped,size_t total,size_t output) {
        pending=nullptr;
        if (total>(1u<<20)) return false;
        offset=bindings[output].offset;length=bindings[output].range;
        Entry *oldest=&entries[0];
        for (auto &e:entries) {
            if (!e.pipeline || (oldest->pipeline && e.age<oldest->age)) oldest=&e;
            if (e.pipeline!=pipeline || e.groups!=groups || e.inputs.size()!=bindings.size()) continue;
            bool same=true;
            for (size_t i=0;i<bindings.size();++i) {
                const auto &a=bindings[i],&b=e.inputs[i];
                // Persistent inputs invalidate their entries on overwrite,
                // eviction and reload before a handle can be reused.
                if (a.range!=b.range || a.offset!=b.offset || (a.buffer==scratch?VK_NULL_HANDLE:a.buffer)!=b.buffer ||
                    (!b.buffer && std::memcmp(e.bytes.data()+a.offset,mapped+a.offset,a.range))) {
                    same=false;break;
                }
            }
            if (!same) continue;
            e.age=++serial;
            std::memcpy(mapped+offset,e.result.data(),length);
            return true;
        }
        oldest->pipeline={};
        oldest->groups=groups;
        oldest->inputs=bindings;
        oldest->bytes.resize(total);
        for (auto &b:oldest->inputs) if (b.buffer==scratch) {
            b.buffer={};
            std::memcpy(oldest->bytes.data()+b.offset,mapped+b.offset,b.range);
        }
        pending=oldest;
        return false;
    }
    void complete(VkPipeline pipeline,const unsigned char *mapped) {
        if (!pending) return;
        pending->result.assign(mapped+offset,mapped+offset+length);
        pending->pipeline=pipeline;
        pending->age=++serial;
        pending=nullptr;
    }
};
}
