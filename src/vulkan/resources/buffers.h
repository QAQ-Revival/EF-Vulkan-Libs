#pragma once
#include "efmi/resources.h"
#include "index_uploads.h"
#include <vulkan/vulkan.h>
#include <map>
#include <tuple>

namespace ef::vk {
struct Signature {
    std::array<unsigned char,64> samples{};
    u32 hash{}, last{}, checked{};
};
struct Region {
    VkDeviceMemory memory;
    VkDeviceSize offset, size;
    bool index{};
    uint64_t serial{};
    std::shared_ptr<const ef::IndexUploads> uploaded;
    bool gpuWritable{},transferDst{},indirect{},inlineTransfers{},sampleIndirect{};
    std::map<std::pair<VkDeviceSize,size_t>,Signature> regions;
};
struct Mapping { const unsigned char *data; VkDeviceSize offset, size; };
struct Bound { VkBuffer buffer; VkDeviceSize offset; };
struct Upload {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    size_t bytes{};
    std::map<std::tuple<size_t,u32,u32>,std::pair<u32,u32>> bounds;
};

std::span<const unsigned char> mapped_bytes(Bound b,VkDeviceSize bytes=VK_WHOLE_SIZE);
u32 region_crc(Region &region,VkDeviceSize offset,std::span<const unsigned char> bytes);
struct CommandState;
ef::View game_view(Bound b,VkDeviceSize length,u32 stride,int id,const CommandState *recording=nullptr);
void release(Upload &u);
bool upload(std::span<const unsigned char> source,Upload &out);
} // namespace ef::vk
