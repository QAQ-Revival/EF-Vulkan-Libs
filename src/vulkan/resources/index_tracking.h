#pragma once
#include "buffers.h"

namespace ef::vk {
struct CommandState;
struct IndexWrite {
    enum Kind { Copy,Update,Fill,Invalidate } kind;
    VkBuffer dst;
    uint64_t serial;
    VkDeviceSize offset,length;
    VkBuffer src{};
    uint64_t sourceSerial{};
    VkDeviceSize sourceOffset{};
    std::shared_ptr<const ef::Bytes> data;
    u32 pattern{};
    bool opaqueSource{};
};
struct PendingIndices {
    uint64_t serial;
    std::shared_ptr<const ef::IndexUploads> base;
    std::shared_ptr<ef::IndexUploads> bytes;
};
using IndexBatch=std::unordered_map<VkBuffer,PendingIndices>;
struct IndexCommands {
    std::vector<IndexWrite> writes;
    IndexBatch local;
    size_t applied{};
};

IndexCommands &index_commands(CommandState &s);
void apply_index_write(IndexBatch &batch,const IndexWrite &write);
std::shared_ptr<const ef::IndexUploads> local_indices(const CommandState &s);
VkResult publish_indices(std::optional<IndexBatch> &batch,VkResult result);
} // namespace ef::vk
