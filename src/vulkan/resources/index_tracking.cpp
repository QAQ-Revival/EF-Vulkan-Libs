#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"

namespace ef::vk {
// Record operations, not the staging pointer. A later upload can change
// mapped data before submission, and a recording may be discarded entirely.
IndexCommands &index_commands(CommandState &s) {
    if (!s.indices) s.indices=std::make_unique<IndexCommands>();
    return *s.indices;
}
static void record_indices(VkCommandBuffer cmd,VkBuffer dst,auto append,bool inlineData=false) {
    if (!active.load()) return;
    std::unique_lock lock(rt->guard);
    auto it=rt->buffers.find(dst);
    if (it==rt->buffers.end() || it->second.gpuWritable) return;
    if (!it->second.index && !it->second.indirect) {
        if (!it->second.inlineTransfers) return;
        // Do not create tracking state for ordinary upload-only recordings.
        // Without a prior inline command no copy can supply proven bytes.
        auto state=rt->commands.find(cmd);
        if (!inlineData && (state==rt->commands.end() || !state->second.indices)) return;
    }
    append(index_commands(rt->commands[cmd]).writes,it->second);
}
static void track_buffer_upload(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,u32 count,const auto *copies) {
    record_indices(cmd,dst,[&](auto &writes,const Region &r) {
        const auto from=rt->buffers.find(src);
        const auto serial=from==rt->buffers.end()?0:from->second.serial;
        for (u32 i=0;i<count;++i) {
            const auto &c=copies[i];
            writes.push_back({IndexWrite::Copy,dst,r.serial,c.dstOffset,c.size,src,serial,c.srcOffset});
            writes.back().opaqueSource=from==rt->buffers.end() || !from->second.inlineTransfers;
        }
    });
}
void VKAPI_CALL onCmdCopyBuffer(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,u32 count,const VkBufferCopy *copies) {
    track_buffer_upload(cmd,src,dst,count,copies);
    api.CmdCopyBuffer(cmd,src,dst,count,copies);
}
void onCmdCopyBuffer2(PFN_vkCmdCopyBuffer2 next,VkCommandBuffer cmd,const VkCopyBufferInfo2 *i) {
    track_buffer_upload(cmd,i->srcBuffer,i->dstBuffer,i->regionCount,i->pRegions);
    next(cmd,i);
}
void onCmdUpdateBuffer(PFN_vkCmdUpdateBuffer next,VkCommandBuffer cmd,VkBuffer dst,VkDeviceSize offset,
                       VkDeviceSize size,const void *data) {
    record_indices(cmd,dst,[&](auto &writes,const Region &r) {
        const auto *p=static_cast<const unsigned char *>(data);
        IndexWrite write{IndexWrite::Update,dst,r.serial,offset,size};
        write.data=std::make_shared<ef::Bytes>(p,p+size);
        writes.push_back(std::move(write));
    },true);
    next(cmd,dst,offset,size,data);
}
void onCmdFillBuffer(PFN_vkCmdFillBuffer next,VkCommandBuffer cmd,VkBuffer dst,VkDeviceSize offset,
                     VkDeviceSize size,u32 pattern) {
    record_indices(cmd,dst,[&](auto &writes,const Region &r) {
        if (offset>=r.size) return;
        const auto length=size==VK_WHOLE_SIZE?(r.size-offset)&~VkDeviceSize(3):size;
        IndexWrite write{IndexWrite::Fill,dst,r.serial,offset,length};
        write.pattern=pattern;
        writes.push_back(std::move(write));
    },true);
    next(cmd,dst,offset,size,pattern);
}

// Neither image readback nor query results are available when recording.
// They may overwrite previous inline arguments or an index upload.
static void invalidate(VkCommandBuffer cmd,VkBuffer buffer) {
    record_indices(cmd,buffer,[&](auto &writes,const Region &r) {
        writes.push_back({IndexWrite::Invalidate,buffer,r.serial,0,r.size});
    });
}
void onCmdCopyImageToBuffer(PFN_vkCmdCopyImageToBuffer next,VkCommandBuffer cmd,VkImage src,VkImageLayout layout,
                            VkBuffer dst,u32 count,const VkBufferImageCopy *regions) {
    invalidate(cmd,dst);
    next(cmd,src,layout,dst,count,regions);
}
void onCmdCopyImageToBuffer2(PFN_vkCmdCopyImageToBuffer2 next,VkCommandBuffer cmd,const VkCopyImageToBufferInfo2 *info) {
    invalidate(cmd,info->dstBuffer);
    next(cmd,info);
}
void onCmdCopyQueryPoolResults(PFN_vkCmdCopyQueryPoolResults next,VkCommandBuffer cmd,VkQueryPool pool,
                               u32 first,u32 count,VkBuffer dst,VkDeviceSize offset,VkDeviceSize stride,VkQueryResultFlags flags) {
    invalidate(cmd,dst);
    next(cmd,pool,first,count,dst,offset,stride,flags);
}

void apply_index_write(IndexBatch &batch,const IndexWrite &w) {
    auto dst=rt->buffers.find(w.dst);
    if (dst==rt->buffers.end() || !dst->second.index || dst->second.serial!=w.serial || w.offset>=dst->second.size ||
        w.length>dst->second.size-w.offset) return;
    auto &pending=batch[w.dst];
    if (pending.serial!=w.serial) {
        auto &base=dst->second.uploaded;
        pending={w.serial,base,base?std::make_shared<ef::IndexUploads>(*base):std::make_shared<ef::IndexUploads>()};
    }
    auto &target=*pending.bytes;
    if (w.kind==IndexWrite::Invalidate) return target.invalidate(w.offset,w.length);
    if (w.kind==IndexWrite::Fill) return target.fill(w.offset,w.length,w.pattern);
    if (w.kind==IndexWrite::Update) return target.write(w.offset,*w.data);

    std::span<const unsigned char> source;
    auto src=rt->buffers.find(w.src);
    if (src!=rt->buffers.end() && src->second.serial==w.sourceSerial && !src->second.gpuWritable) {
        const auto prev=batch.find(w.src);
        if (prev!=batch.end() && prev->second.serial==w.sourceSerial)
            source=prev->second.bytes->read(w.sourceOffset,w.length);
        else if (!src->second.transferDst)
            source=mapped_bytes({w.src,w.sourceOffset},w.length);
        else if (src->second.uploaded)
            source=src->second.uploaded->read(w.sourceOffset,w.length);
    }
    if (source.size()!=w.length) target.invalidate(w.offset,w.length);
    else if (w.src==w.dst)
        target.write(w.offset,ef::Bytes(source.begin(),source.end()));
    else target.write(w.offset,source);
}

// Most transfer command buffers have no draws. Only build a local preview
// when an indexed draw in this same recording could match an override.
std::shared_ptr<const ef::IndexUploads> local_indices(const CommandState &s) {
    if (!s.indices) return {};
    auto &ops=*s.indices;
    while (ops.applied<ops.writes.size()) apply_index_write(ops.local,ops.writes[ops.applied++]);
    auto it=ops.local.find(s.ib.buffer);
    return it==ops.local.end()?nullptr:it->second.bytes;
}
VkResult publish_indices(std::optional<IndexBatch> &batch,VkResult result) {
    if (result!=VK_SUCCESS || !batch) return result;
    std::unique_lock lock(rt->guard);
    for (auto &[handle,upload]:*batch) {
        auto it=rt->buffers.find(handle);
        if (it==rt->buffers.end() || it->second.serial!=upload.serial) continue;
        // Concurrent queues may complete their host calls in either order.
        // Don't restore a base snapshot replaced during the driver call.
        if (it->second.uploaded==upload.base) it->second.uploaded=std::move(upload.bytes);
        else it->second.uploaded.reset();
        it->second.regions.clear();
    }
    return result;
}
} // namespace ef::vk
