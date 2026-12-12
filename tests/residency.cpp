#include "compute/file_textures.h"
#include "vulkan/frame/memory_budget.h"
#include "vulkan/api.h"
#include <cstring>
#include <iostream>

#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)
using namespace ef;
namespace {
constexpr uint64_t MiB=1ull<<20;
std::shared_ptr<Texture> image() {
    auto t=std::make_shared<Texture>();
    t->width=t->height=4096;t->mips=1;
    t->format=VK_FORMAT_R8G8B8A8_UNORM;
    t->allocation=64*MiB;
    return t;
}
}

int main() {
    FileTextures files;
    files.frame(100);
    Data a,b,explicitColor;
    a.file=b.file=explicitColor.file=L"same.dds";
    explicitColor.format="r8g8b8a8_unorm_srgb";
    files.add(a,image());
    CHECK(!files.get(explicitColor));
    CHECK(files.get(b)==a.uploaded() && b.width==4096 && b.format=="dxgi28");
    CHECK(files.bytes==64*MiB && files.shared==1);
    auto alias=b;
    auto recording=b.uploaded();
    files.frame(5000);
    files.budget(1100*MiB,1000*MiB,1600*MiB);
    files.frame(5010);
    CHECK(files.evicted==0 && recording==alias.uploaded());
    recording.reset();
    files.budget(1100*MiB,1000*MiB,1600*MiB);
    // A label or outfit reused after the sample is still live.
    CHECK(files.get(alias));
    files.frame(5020);
    CHECK(files.evicted==0);
    files.frame(8000);
    files.budget(350*MiB,1000*MiB,1600*MiB);
    files.frame(8010);
    CHECK(files.evicted==0);
    files.budget(950*MiB,1000*MiB,1600*MiB);
    files.frame(8020);
    CHECK(files.evicted==1 && !a.uploaded() && !b.uploaded() && !alias.uploaded());
    CHECK(files.bytes==0 && files.freed==64*MiB);
    files.add(a,image());
    auto edited=a;
    edited.texture=image();
    CHECK(edited.uploaded()!=files.get(a));
    recording=a.uploaded();
    files.clear();
    CHECK(recording && edited.uploaded() && !files.bytes);
    recording.reset();
    CHECK(!a.uploaded() && edited.uploaded());

    // No budget extension. Limit only reloadable images by heap size.
    for (int i=0;i<9;i++) {
        Data file;
        file.file=std::to_string(i)+".dds";
        files.add(file,image());
    }
    files.frame(11000);
    files.budget(0,0,6*64*MiB);
    files.frame(11010);
    CHECK(files.bytes==5*64*MiB);
    files.frame(11020);
    CHECK(files.bytes==64*MiB && files.peak==9*64*MiB);
    files.clear();

    vk::MemoryBudget budget;
    VkPhysicalDeviceMemoryProperties props{};
    props.memoryHeapCount=3;
    props.memoryHeaps[0]={10000*MiB,0};
    props.memoryHeaps[1]={512*MiB,VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    props.memoryHeaps[2]={8192*MiB,VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    auto gpu=reinterpret_cast<VkPhysicalDevice>(1);
    budget.start(gpu,props,VK_API_VERSION_1_2);
    CHECK(budget.capacity==8192*MiB && !budget.gpu);
    vk::api.EnumerateDeviceExtensionProperties=[](VkPhysicalDevice,const char *,u32 *count,VkExtensionProperties *extensions) {
        *count=1;
        if (extensions) std::memcpy(extensions[0].extensionName,VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,sizeof(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME));
        return VK_SUCCESS;
    };
    vk::api.GetPhysicalDeviceMemoryProperties2=[](VkPhysicalDevice,VkPhysicalDeviceMemoryProperties2 *p) {
        p->memoryProperties.memoryHeapCount=3;
        auto *stats=static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT *>(p->pNext);
        stats->heapBudget[2]=7300*MiB;stats->heapUsage[2]=7100*MiB;
    };
    budget.start(gpu,props,VK_API_VERSION_1_2);
    CHECK(budget.due(12) && !budget.due(1011) && budget.due(1012));
    budget.sample();
    CHECK(budget.usage==7100*MiB && budget.limit==7300*MiB && budget.peak==budget.usage);
}
