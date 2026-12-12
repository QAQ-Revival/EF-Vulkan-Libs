#include "vulkan/frame/surface.h"
#include <sstream>

namespace {
unsigned calls{};
bool incomplete{};
const auto first=reinterpret_cast<VkImage>(uintptr_t(12121212));
const auto second=reinterpret_cast<VkImage>(uintptr_t(34343434));

VkResult VKAPI_CALL enumerate(VkDevice,VkSwapchainKHR,uint32_t *count,VkImage *images) {
    ++calls;
    if (!images) {*count=2;return VK_SUCCESS;}
    if (*count!=2) return VK_ERROR_UNKNOWN;
    images[0]=first;
    if (incomplete) {*count=1;return VK_INCOMPLETE;}
    images[1]=second;
    return VK_SUCCESS;
}
}

int main() {
    ef::vk::Surface surface;
    surface.format=VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    surface.colorSpace=VK_COLOR_SPACE_HDR10_ST2084_EXT;
    surface.extent={1920,1080};
    if (surface.presentation(1,0) || surface.trace_image(1,first) || calls) return 1;

    // A failed query must not publish partial IDs, retry on every draw or
    // poison a later menu initialisation.
    incomplete=true;
    surface.capture_images(1,{}, {},enumerate);
    surface.capture_images(1,{}, {},enumerate);
    if (surface.trace_image(1,first) || surface.presentation(1,0) || surface.failed || calls!=2) return 2;
    incomplete=false;
    surface.capture_images(2,{}, {},enumerate);
    auto present=surface.presentation(2,1);
    if (!present || !present->image || present->image!=surface.trace_image(2,second) ||
        present->image==surface.trace_image(2,first) || surface.presentation(2,2) || calls!=4) return 3;
    if (surface.presentation(3,1) || surface.trace_image(3,second) || !surface.slots.empty() || surface.pass) return 4;

    surface.capture_images(4,{}, {},enumerate);
    if (calls!=4 || surface.trace_image(4,second)!=present->image) return 5;
    // A new swapchain can reuse the same handle values. An in-flight
    // present still describes the old generation.
    surface={};
    surface.capture_images(5,{}, {},enumerate);
    auto replacement=surface.presentation(5,1);
    if (!replacement || replacement->image==present->image || replacement->chain==present->chain) return 6;
    std::ostringstream log;
    present->write(log,VK_SUBOPTIMAL_KHR,false);
    const auto line=log.str();
    if (!line.starts_with("hunt present frame=2 chain=s") ||
        line.find(" image=swap"+std::to_string(present->image)+" index=1 extent=1920x1080")==line.npos ||
        line.find(" colorSpace="+std::to_string(VK_COLOR_SPACE_HDR10_ST2084_EXT))==line.npos ||
        line.find(" result="+std::to_string(VK_SUBOPTIMAL_KHR))==line.npos ||
        line.find("12121212")!=line.npos || line.find("34343434")!=line.npos) return 7;
    std::ostringstream grouped;
    replacement->write(grouped,VK_ERROR_OUT_OF_DATE_KHR,true);
    if (grouped.str().find(" groupResult="+std::to_string(VK_ERROR_OUT_OF_DATE_KHR))==line.npos) return 8;
}
