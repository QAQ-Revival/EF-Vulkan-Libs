#pragma once
#include "shader.h"

namespace ef {
struct ImagePixels {
    VkFormat format{};
    u32 width{}, height{};
    Bytes bytes;
};
struct Texture {
    VkDevice device{};
    VkImage image{};
    VkImageView view{};
    VkImageView alternate{};
    VkDeviceMemory memory{};
    VkFormat format{};
    u32 width{},height{};
    PFN_vkDestroyImage destroy{};
    PFN_vkCreateImageView createView{};
    PFN_vkDestroyImageView destroyView{};
    PFN_vkFreeMemory freeMemory{};
    ~Texture();
    VkImageView sampled(uint16_t requested);
};
VkFormat paired_format(VkFormat format);
bool read_pixels(const std::filesystem::path &file,ImagePixels &out);
VkFormat image_format(u32 dxgi);
u32 dxgi_format(VkFormat format);
size_t image_bytes(VkFormat format,u32 width,u32 height);
}
