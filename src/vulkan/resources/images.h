#pragma once
#include "efmi/image_file.h"
#include "efmi/text_layout.h"
#include <vulkan/vulkan.h>

namespace ef {
struct ImagePixels {
    VkFormat format{};
    VkComponentMapping components{};
    u32 width{}, height{};
    Bytes bytes;
    std::vector<VkBufferImageCopy> levels;
};
struct Texture {
    VkDevice device{};
    VkImage image{};
    VkImageView view{};
    VkImageView alternate{};
    VkImageView base{};
    VkDeviceMemory memory{};
    uint64_t allocation{},lastSampleMs{},fileGeneration{};
    std::shared_ptr<const GlyphWidths> glyphs;
    VkFormat format{};
    VkComponentMapping components{};
    u32 width{},height{},mips=1;
    PFN_vkDestroyImage destroy{};
    PFN_vkCreateImageView createView{};
    PFN_vkDestroyImageView destroyView{};
    PFN_vkFreeMemory freeMemory{};
    ~Texture();
    bool compatible(bool uintImage=false,bool sintImage=false) const;
    VkImageView sampled(uint16_t requested);
    VkImageView storage();
};
VkFormat paired_format(VkFormat format);
bool plan_levels(ImagePixels &out,u32 count);
bool read_pixels(const std::filesystem::path &file,ImagePixels &out);
bool read_pixels(const std::filesystem::path &file,ImagePixels &out,const PixelDestination &destination);
VkFormat image_format(u32 dxgi);
u32 dxgi_format(VkFormat format);
size_t image_bytes(VkFormat format,u32 width,u32 height);
}
