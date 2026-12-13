#pragma once
#include "vulkan/runtime_state.h"
#include <cstring>

namespace inline_fixture {
inline void record(VkCommandBuffer cmd,VkBuffer b,VkBuffer deviceIB,const uint16_t *indices,
                   void *dst,PFN_vkCmdFillBuffer CmdFillBuffer,PFN_vkCmdCopyBuffer CmdCopyBuffer,
                   PFN_vkCmdUpdateBuffer CmdUpdateBuffer) {
    // Both first-frame triangles straddle an upload boundary. Neither
    // can match by reading the device allocation on the host.
    CmdFillBuffer(cmd,deviceIB,0,4,0);
    CmdUpdateBuffer(cmd,deviceIB,4,4,indices+2);
    // The last range is for the following submission. Change it on
    // the host *after* recording, while the staging memory is still idle.
    memset(static_cast<char*>(dst)+288,1,8);
    VkBufferCopy copies[]={{8,8,4},{288,12,8}};
    CmdCopyBuffer(cmd,b,deviceIB,2,copies);
    VkDrawIndexedIndirectCommand indirect[]={{3,1,0,0,0},{3,1,3,0,0}};
    CmdUpdateBuffer(cmd,deviceIB,24,8,indirect);
    CmdFillBuffer(cmd,deviceIB,32,12,0);
    CmdUpdateBuffer(cmd,deviceIB,44,sizeof(indirect[1]),&indirect[1]);
    indirect[0]={};indirect[1]={};
    // A dynamic constant window exists only in device storage. Copy its
    // completed value, then overwrite the source before the indexed draw.
    const float firstPair[]={1,2};
    CmdUpdateBuffer(cmd,deviceIB,768,8,firstPair);
    CmdFillBuffer(cmd,deviceIB,776,8,0);
    VkMemoryBarrier copyReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    copyReady.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;copyReady.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&copyReady,0,nullptr,0,nullptr);
    VkBufferCopy configCopy{768,512,16};
    CmdCopyBuffer(cmd,deviceIB,deviceIB,1,&configCopy);
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,0,nullptr);
    CmdFillBuffer(cmd,deviceIB,768,16,0);
    VkMemoryBarrier indexReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    indexReady.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    indexReady.dstAccessMask=VK_ACCESS_INDEX_READ_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT|VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_VERTEX_INPUT_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT|
                         VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0,1,&indexReady,0,nullptr,0,nullptr);
}

inline bool check(VkCommandBuffer cmd,VkBuffer deviceIB,ef::u32 offset) {
    const auto &state=ef::vk::rt->commands.at(cmd);
    auto view=ef::vk::game_view({deviceIB,offset},16,16,0,&state);
    const float expected[]={1,2,0,0};
    auto bytes=view.read();
    return bytes.size()==sizeof(expected) && !std::memcmp(bytes.data(),expected,sizeof(expected)) &&
           ef::vk::game_view({deviceIB,offset-4},20,16,0,&state).read().empty();
}
}
