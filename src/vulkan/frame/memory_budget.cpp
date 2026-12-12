#include "memory_budget.h"
#include "vulkan/api.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace ef::vk {
void MemoryBudget::start(VkPhysicalDevice device,const VkPhysicalDeviceMemoryProperties &props,uint32_t version) {
    *this={};
    for (uint32_t i=0;i<props.memoryHeapCount;++i) {
        auto &heap=props.memoryHeaps[i];
        if ((heap.flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heap.size>capacity) {
            local=i;
            capacity=heap.size;
        }
    }
    if (!capacity || version<VK_API_VERSION_1_1 ||
        !api.GetPhysicalDeviceMemoryProperties2 || !api.EnumerateDeviceExtensionProperties) return;
    uint32_t count{};
    if (api.EnumerateDeviceExtensionProperties(device,nullptr,&count,nullptr)!=VK_SUCCESS || !count) return;
    std::vector<VkExtensionProperties> extensions(count);
    if (api.EnumerateDeviceExtensionProperties(device,nullptr,&count,extensions.data())!=VK_SUCCESS) return;
    for (auto &ext:extensions) {
        if (!std::strcmp(ext.extensionName,VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
            gpu=device;
            return;
        }
    }
}

bool MemoryBudget::due(uint64_t ms) {
    if (ms<next) return false;
    next=ms+1000;
    return true;
}

void MemoryBudget::sample() {
    if (!gpu) return;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2,&budget};
    api.GetPhysicalDeviceMemoryProperties2(gpu,&properties);
    if (local>=properties.memoryProperties.memoryHeapCount) return;
    usage=budget.heapUsage[local];
    limit=budget.heapBudget[local];
    peak=std::max(peak,usage);
}
} // namespace ef::vk
