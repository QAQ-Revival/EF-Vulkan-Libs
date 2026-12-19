#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "vulkan/runtime.h"
#include "vulkan/runtime_state.h"
#include "vulkan/frame/hdr_output.h"
#include "vulkan/frame/hdr_scene.h"
#include "vulkan/frame/hdr_math.h"
namespace fs=std::filesystem;
using u32=uint32_t;
#define CHECK(x) do{if (!(x)){std::cerr<<"Line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
#define VK(x) CHECK((x)==VK_SUCCESS)

// Two cases under the validation layer.
// Default: a fake layer below stands in for Streamline's proxy images, so the
//   encoded A2B10G10R10 pixels can be read back and compared with hdr_math.h,
//   with and without a scene colour.
// --present: a hidden window swapchain created directly through the loader.
//   With HDR10 on offer the game gets stand-ins and the real image holds PQ;
//   otherwise the request passes through unchanged.
namespace {
constexpr VkExtent2D extent{64,32};
VkDevice device{};
VkPhysicalDeviceMemoryProperties memory{};
VkQueue queue{};
VkCommandPool pool{};
VkBuffer pixel{};
void *mapped{};
std::vector<VkImage> lower;
std::vector<VkDeviceMemory> lowerMemory;
VkFormat requestedFormat{};
VkColorSpaceKHR requestedSpace{};
uint32_t readback{};
bool presented{};
const auto fakeChain=reinterpret_cast<VkSwapchainKHR>(uintptr_t(0x5157));

u32 memory_type(u32 bits,VkMemoryPropertyFlags flags) {
    for (u32 i=0;i<memory.memoryTypeCount;++i)
        if ((bits&1u<<i) && (memory.memoryTypes[i].propertyFlags&flags)==flags) return i;
    return UINT32_MAX;
}
VkDeviceMemory bind(VkImage image,VkMemoryPropertyFlags flags) {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device,image,&req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=req.size;ai.memoryTypeIndex=memory_type(req.memoryTypeBits,flags);
    VkDeviceMemory m{};
    if (vkAllocateMemory(device,&ai,nullptr,&m)!=VK_SUCCESS || vkBindImageMemory(device,image,m,0)!=VK_SUCCESS) return {};
    return m;
}
VkBuffer host_buffer(VkDeviceSize size,VkBufferUsageFlags usage,VkDeviceMemory &m,void *&data) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size=size;bi.usage=usage;
    VkBuffer b{};
    if (vkCreateBuffer(device,&bi,nullptr,&b)!=VK_SUCCESS) return {};
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device,b,&req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=req.size;
    ai.memoryTypeIndex=memory_type(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(device,&ai,nullptr,&m)!=VK_SUCCESS || vkBindBufferMemory(device,b,m,0)!=VK_SUCCESS ||
        vkMapMemory(device,m,0,size,0,&data)!=VK_SUCCESS) return {};
    return b;
}
void barrier(VkCommandBuffer cmd,VkImage image,VkImageLayout from,VkImageLayout to,VkAccessFlags src,VkAccessFlags dst,
             VkPipelineStageFlags srcStage,VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    b.oldLayout=from;b.newLayout=to;b.srcAccessMask=src;b.dstAccessMask=dst;
    vkCmdPipelineBarrier(cmd,srcStage,dstStage,0,0,nullptr,0,nullptr,1,&b);
}
VkCommandBuffer begin() {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool=pool;ai.commandBufferCount=1;
    VkCommandBuffer cmd{};
    vkAllocateCommandBuffers(device,&ai,&cmd);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd,&bi);
    return cmd;
}
// Submit and wait. Optional wait and signal semaphores.
bool finish(VkCommandBuffer cmd,VkSemaphore wait=nullptr,VkSemaphore signal=nullptr) {
    vkEndCommandBuffer(cmd);
    const VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&cmd;
    if (wait) {si.waitSemaphoreCount=1;si.pWaitSemaphores=&wait;si.pWaitDstStageMask=&stage;}
    if (signal) {si.signalSemaphoreCount=1;si.pSignalSemaphores=&signal;}
    const bool ok=vkQueueSubmit(queue,1,&si,nullptr)==VK_SUCCESS && vkQueueWaitIdle(queue)==VK_SUCCESS;
    vkFreeCommandBuffers(device,pool,1,&cmd);
    return ok;
}
void copy_centre(VkCommandBuffer cmd,VkImage image) {
    VkBufferImageCopy region{};
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    region.imageOffset={int(extent.width/2),int(extent.height/2),0};
    region.imageExtent={1,1,1};
    vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,pixel,1,&region);
}

VkResult VKAPI_CALL fake_create(VkDevice d,const VkSwapchainCreateInfoKHR *ci,const VkAllocationCallbacks *,VkSwapchainKHR *out) {
    requestedFormat=ci->imageFormat;requestedSpace=ci->imageColorSpace;
    for (u32 i=0;i<3;++i) {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType=VK_IMAGE_TYPE_2D;ii.format=ci->imageFormat;ii.extent={ci->imageExtent.width,ci->imageExtent.height,1};
        ii.mipLevels=ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.usage=ci->imageUsage;
        VkImage image{};
        if (vkCreateImage(d,&ii,nullptr,&image)!=VK_SUCCESS) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        lower.push_back(image);
        lowerMemory.push_back(bind(image,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    }
    *out=fakeChain;
    return VK_SUCCESS;
}
VkResult VKAPI_CALL fake_images(VkDevice,VkSwapchainKHR,u32 *count,VkImage *images) {
    if (!images) {*count=u32(lower.size());return VK_SUCCESS;}
    *count=std::min(*count,u32(lower.size()));
    std::copy_n(lower.begin(),*count,images);
    return *count<lower.size()?VK_INCOMPLETE:VK_SUCCESS;
}
// Streamline's place: consume the wait and read what the encoder wrote.
VkResult VKAPI_CALL fake_present(VkQueue,const VkPresentInfoKHR *info) {
    auto cmd=begin();
    const auto image=lower[info->pImageIndices[0]];
    barrier(cmd,image,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,VK_ACCESS_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    copy_centre(cmd,image);
    barrier(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,0,0,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    if (info->waitSemaphoreCount!=1 || !finish(cmd,info->pWaitSemaphores[0])) return VK_ERROR_DEVICE_LOST;
    std::memcpy(&readback,mapped,4);
    presented=true;
    return VK_SUCCESS;
}
void VKAPI_CALL fake_destroy(VkDevice d,VkSwapchainKHR,const VkAllocationCallbacks *) {
    for (auto i:lower) vkDestroyImage(d,i,nullptr);
    for (auto m:lowerMemory) vkFreeMemory(d,m,nullptr);
    lower.clear();lowerMemory.clear();
}

// The game's 32-slice strip with its curve and no grading.
std::vector<float> neutral_strip() {
    std::vector<float> rgba(1024*32*4);
    auto linear=[](float logc){return std::max((std::pow(10.f,(logc-0.386036f)/0.244161f)-0.047996f)/5.555556f,0.f);};
    for (int y=0;y<32;++y)
        for (int x=0;x<1024;++x) {
            float *p=&rgba[(size_t(y)*1024+x)*4];
            p[0]=ef::hdr::tone(linear((x%32)/31.f));
            p[1]=ef::hdr::tone(linear(y/31.f));
            p[2]=ef::hdr::tone(linear((x/32)/31.f));
            p[3]=1;
        }
    return rgba;
}
float unorm8(float v) {return std::round(std::clamp(v,0.f,1.f)*255)/255;}
bool matches(uint32_t packed,ef::hdr::Float3 expected,int tolerance,const char *what) {
    const int got[]={int(packed&1023),int(packed>>10&1023),int(packed>>20&1023)};
    const int want[]={int(std::lround(expected.r*1023)),int(std::lround(expected.g*1023)),int(std::lround(expected.b*1023))};
    std::cout<<what<<" PQ codes "<<got[0]<<' '<<got[1]<<' '<<got[2]<<" expected "<<want[0]<<' '<<want[1]<<' '<<want[2]<<'\n';
    for (int i=0;i<3;++i) if (std::abs(got[i]-want[i])>tolerance) return false;
    return true;
}
}

int main(int argc,char **argv) {
    const bool direct=argc==2 && std::string_view(argv[1])=="--present";
    const fs::path root=direct?"hdr-present-case":"hdr-output-case";
    fs::create_directories(root/"Mods");
    std::ofstream(root/"ef-vulkan-hdr.ini")<<"[hdr]\nenabled=on\npaper_white=203\npeak=1000\nhighlights=1\ncurve=gamma22\n";
    HINSTANCE app=GetModuleHandleW(nullptr);
    HWND window=CreateWindowExW(0,L"STATIC",L"EF Vulkan HDR test",WS_POPUP,0,0,extent.width,extent.height,nullptr,nullptr,app,nullptr);
    CHECK(window);
    CHECK(ef::vk::start_runtime(GetModuleHandleW(L"vulkan-1.dll"),root));
    std::vector<const char *> extensions{VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    u32 n=0;
    VK(vkEnumerateInstanceExtensionProperties(nullptr,&n,nullptr));
    std::vector<VkExtensionProperties> available(n);
    VK(vkEnumerateInstanceExtensionProperties(nullptr,&n,available.data()));
    for (const auto &e:available)
        if (!std::strcmp(e.extensionName,VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) extensions.push_back(e.extensionName);
    VkApplicationInfo appInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    appInfo.apiVersion=VK_API_VERSION_1_2;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo=&appInfo;ii.enabledExtensionCount=u32(extensions.size());ii.ppEnabledExtensionNames=extensions.data();
    VkInstance instance;
    VK(vkCreateInstance(&ii,nullptr,&instance));
    VkWin32SurfaceCreateInfoKHR wi{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    wi.hinstance=app;wi.hwnd=window;
    VkSurfaceKHR surface;
    VK(vkCreateWin32SurfaceKHR(instance,&wi,nullptr,&surface));
    VK(vkEnumeratePhysicalDevices(instance,&n,nullptr));
    std::vector<VkPhysicalDevice> devices(n);
    VK(vkEnumeratePhysicalDevices(instance,&n,devices.data()));
    VkPhysicalDevice gpu{};
    for (auto candidate:devices) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(candidate,&p);
        if (p.vendorID==0x10de) {gpu=candidate;break;}
    }
    CHECK(gpu);
    vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
    u32 family=0;
    for (;family<n;++family) {
        VkBool32 supported=VK_FALSE;
        VK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu,family,surface,&supported));
        if ((families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT) && supported) break;
    }
    CHECK(family<n);
    float priority=1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
    const char *ext=VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;di.enabledExtensionCount=1;di.ppEnabledExtensionNames=&ext;
    auto create=reinterpret_cast<PFN_vkCreateDevice>(vkGetInstanceProcAddr(instance,"vkCreateDevice"));
    VK(create(gpu,&di,nullptr,&device));
    CHECK(ef::vk::active.load()==device);
    auto get=reinterpret_cast<PFN_vkGetDeviceProcAddr>(vkGetInstanceProcAddr(instance,"vkGetDeviceProcAddr"));
#define API(x) auto x=reinterpret_cast<PFN_vk##x>(get(device,"vk" #x)); CHECK(x)
    API(GetDeviceQueue);API(CreateSwapchainKHR);API(GetSwapchainImagesKHR);API(QueuePresentKHR);API(DestroySwapchainKHR);
    API(CreateImageView);API(DestroyImageView);API(DestroyDevice);
#undef API
    GetDeviceQueue(device,family,0,&queue);
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.queueFamilyIndex=family;
    VK(vkCreateCommandPool(device,&pc,nullptr,&pool));
    VkDeviceMemory pixelMemory{};
    pixel=host_buffer(4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,pixelMemory,mapped);
    CHECK(pixel);
    VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore rendered{},acquired{};
    VK(vkCreateSemaphore(device,&semInfo,nullptr,&rendered));
    VK(vkCreateSemaphore(device,&semInfo,nullptr,&acquired));
    const ef::hdr::Params params;
    const auto strip=neutral_strip();
    const ef::hdr::Lut cpuLut{1024,32,strip.data()};
    const float grey=128/255.f;
    const auto sdrOnly=ef::hdr::encode(cpuLut,{{grey,grey,grey},0,false,{}},params);
    {
        std::unique_lock lock(ef::vk::rt->guard);
        CHECK(ef::vk::hdr_wanted() && ef::vk::hdr_engaged() && !ef::vk::hdr_active());
    }
    const VkImageUsageFlags usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    if (direct) {
        VkSurfaceCapabilitiesKHR caps{};
        VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu,surface,&caps));
        VK(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu,surface,&n,nullptr));
        std::vector<VkSurfaceFormatKHR> formats(n);
        VK(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu,surface,&n,formats.data()));
        const bool hdr10=std::any_of(formats.begin(),formats.end(),[](const auto &f){
            return f.format==VK_FORMAT_A2B10G10R10_UNORM_PACK32 && f.colorSpace==VK_COLOR_SPACE_HDR10_ST2084_EXT;});
        CHECK(std::any_of(formats.begin(),formats.end(),[](const auto &f){return f.format==VK_FORMAT_R8G8B8A8_UNORM;}));
        CHECK((caps.supportedUsageFlags&usage)==usage);
        VkSwapchainCreateInfoKHR si{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        si.surface=surface;si.minImageCount=std::max(caps.minImageCount,2u);si.imageFormat=VK_FORMAT_R8G8B8A8_UNORM;
        si.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;si.imageExtent=caps.currentExtent;si.imageArrayLayers=1;
        si.imageUsage=usage;si.preTransform=caps.currentTransform;si.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        si.presentMode=VK_PRESENT_MODE_FIFO_KHR;
        CHECK(si.imageExtent.width==extent.width && si.imageExtent.height==extent.height);
        VkSwapchainKHR swap;
        VK(CreateSwapchainKHR(device,&si,nullptr,&swap));
        VK(GetSwapchainImagesKHR(device,swap,&n,nullptr));
        std::vector<VkImage> images(n);
        VK(GetSwapchainImagesKHR(device,swap,&n,images.data()));
        std::vector<VkImage> real(n);
        u32 realCount=n;
        VK(ef::vk::api.GetSwapchainImagesKHR(device,swap,&realCount,real.data()));
        {
            std::unique_lock lock(ef::vk::rt->guard);
            const auto &registered=ef::vk::rt->surfaces.at(swap);
            CHECK(registered.standIns==hdr10 && ef::vk::hdr_active()==hdr10);
            CHECK(registered.serial(images.front()) && registered.format==VK_FORMAT_R8G8B8A8_UNORM);
            for (u32 i=0;i<n;++i) CHECK(ef::vk::hdr_stand_in(images[i])==hdr10 && (images[i]!=real[i])==hdr10);
        }
        if (!hdr10) std::cout<<"Display offers no HDR10: swapchain request passed through unchanged\n";
        std::vector<bool> shown(n);
        u32 checked=0;
        for (u32 frame=0;hdr10 && frame<n+3;++frame) {
            u32 index=0;
            VK(vkAcquireNextImageKHR(device,swap,5000000000ull,acquired,nullptr,&index));
            auto cmd=begin();
            if (shown[index]) {
                // The real image keeps the previous encode until this frame's pass.
                barrier(cmd,real[index],VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,0,
                        VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
                copy_centre(cmd,real[index]);
            }
            barrier(cmd,images[index],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,
                    VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
            const VkClearColorValue colour{{grey,grey,grey,0}};
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdClearColorImage(cmd,images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&colour,1,&range);
            barrier(cmd,images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_ACCESS_TRANSFER_WRITE_BIT,0,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            CHECK(finish(cmd,acquired,rendered));
            if (shown[index]) {
                std::memcpy(&readback,mapped,4);
                CHECK(matches(readback,sdrOnly,1,"Swapchain"));
                ++checked;
            }
            VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            pi.waitSemaphoreCount=1;pi.pWaitSemaphores=&rendered;
            pi.swapchainCount=1;pi.pSwapchains=&swap;pi.pImageIndices=&index;
            VK(QueuePresentKHR(queue,&pi));
            VK(vkQueueWaitIdle(queue));
            shown[index]=true;
        }
        CHECK(!hdr10 || checked);
        DestroySwapchainKHR(device,swap,nullptr);
        std::unique_lock lock(ef::vk::rt->guard);
        CHECK(!ef::vk::rt->surfaces.contains(swap) && !ef::vk::hdr_active());
    } else {
        {
            std::unique_lock lock(ef::vk::rt->guard);
            ef::vk::hdr_assume_layer_for_tests();
        }
        // The game's grading strip, registered like any game view.
        VkImageCreateInfo li{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        li.imageType=VK_IMAGE_TYPE_2D;li.format=VK_FORMAT_R32G32B32A32_SFLOAT;li.extent={1024,32,1};
        li.mipLevels=li.arrayLayers=1;li.samples=VK_SAMPLE_COUNT_1_BIT;
        li.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VkImage lut{};
        VK(vkCreateImage(device,&li,nullptr,&lut));
        auto lutMemory=bind(lut,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        CHECK(lutMemory);
        VkDeviceMemory uploadMemory{};
        void *upload{};
        auto staging=host_buffer(strip.size()*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,uploadMemory,upload);
        CHECK(staging);
        std::memcpy(upload,strip.data(),strip.size()*4);
        {
            auto cmd=begin();
            barrier(cmd,lut,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy region{};
            region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={1024,32,1};
            vkCmdCopyBufferToImage(cmd,staging,lut,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
            barrier(cmd,lut,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            CHECK(finish(cmd));
        }
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=lut;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=li.format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VkImageView lutView{};
        VK(CreateImageView(device,&vi,nullptr,&lutView));

        const ef::vk::HdrNext next{fake_create,fake_images,fake_present,fake_destroy};
        VkSwapchainCreateInfoKHR si{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        si.minImageCount=3;si.imageFormat=VK_FORMAT_R8G8B8A8_UNORM;si.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        si.imageExtent=extent;si.imageArrayLayers=1;si.imageUsage=usage;
        VkSwapchainKHR chain{};
        VK(ef::vk::hdr_interposer_create(next,device,&si,nullptr,&chain));
        CHECK(chain==fakeChain && requestedFormat==VK_FORMAT_A2B10G10R10_UNORM_PACK32 &&
              requestedSpace==VK_COLOR_SPACE_HDR10_ST2084_EXT && lower.size()==3);
        u32 count=0;
        VK(ef::vk::hdr_interposer_images(next,device,chain,&count,nullptr));
        CHECK(count==3);
        std::vector<VkImage> images(3);
        count=2;
        CHECK(ef::vk::hdr_interposer_images(next,device,chain,&count,images.data())==VK_INCOMPLETE && count==2);
        count=3;
        VK(ef::vk::hdr_interposer_images(next,device,chain,&count,images.data()));
        {
            std::unique_lock lock(ef::vk::rt->guard);
            CHECK(ef::vk::hdr_active() && ef::vk::rt->surfaces.at(chain).standIns);
            for (u32 i=0;i<3;++i) CHECK(ef::vk::hdr_stand_in(images[i]) && images[i]!=lower[i]);
        }
        const ef::hdr::Float3 scene{4,4,4};
        const auto sdr=ef::hdr::grade(cpuLut,scene);
        const ef::hdr::Float3 predicted{unorm8(ef::hdr::srgb_encode(sdr.r)),unorm8(ef::hdr::srgb_encode(sdr.g)),
                                        unorm8(ef::hdr::srgb_encode(sdr.b))};
        const ef::hdr::Float3 ui{unorm8(0.3f),unorm8(0.6f),unorm8(0.1f)};
        struct Frame {const char *name;ef::hdr::Float3 standIn;float alpha;bool scene;int tolerance;};
        const Frame frames[]={
            {"SDR only",{grey,grey,grey},0,false,1},
            {"Scene highlight",predicted,0,true,6},
            {"Opaque interface",ui,1,true,1}
        };
        for (u32 index=0;index<3;++index) {
            const auto &f=frames[index];
            auto cmd=begin();
            if (f.scene) {
                std::unique_lock lock(ef::vk::rt->guard);
                auto target=ef::vk::hdr_scene_target(extent);
                CHECK(target);
                VkClearValue clear{};
                clear.color={{scene.r,scene.g,scene.b,1}};
                VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
                rp.renderPass=ef::vk::hdr_scene_pass();rp.framebuffer=target->framebuffer;rp.renderArea.extent=extent;
                rp.clearValueCount=1;rp.pClearValues=&clear;
                vkCmdBeginRenderPass(cmd,&rp,VK_SUBPASS_CONTENTS_INLINE);
                vkCmdEndRenderPass(cmd);
                ef::vk::SceneRecord record{target,lutView,ef::vk::rt->desc.imageViews.at(lutView).serial,1024,32};
                ef::vk::hdr_scene_register(images[index],std::move(record));
            }
            barrier(cmd,images[index],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,
                    VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
            const VkClearColorValue colour{{f.standIn.r,f.standIn.g,f.standIn.b,f.alpha}};
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdClearColorImage(cmd,images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&colour,1,&range);
            barrier(cmd,images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_ACCESS_TRANSFER_WRITE_BIT,0,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            CHECK(finish(cmd,nullptr,rendered));
            VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            pi.waitSemaphoreCount=1;pi.pWaitSemaphores=&rendered;
            pi.swapchainCount=1;pi.pSwapchains=&chain;pi.pImageIndices=&index;
            presented=false;
            VK(ef::vk::hdr_interposer_present(next,queue,&pi));
            CHECK(presented);
            const auto expected=ef::hdr::encode(cpuLut,{f.standIn,f.alpha,f.scene,scene},params);
            CHECK(matches(readback,expected,f.tolerance,f.name));
            // The highlight really is brighter than SDR white at paper white (PQ 0.5807).
            if (f.scene && !f.alpha) CHECK(int(readback&1023)>620);
        }
        ef::vk::hdr_interposer_destroy(next,device,chain,nullptr);
        CHECK(lower.empty());
        {
            std::unique_lock lock(ef::vk::rt->guard);
            CHECK(!ef::vk::hdr_active() && !ef::vk::rt->surfaces.contains(chain));
            for (auto image:images) CHECK(!ef::vk::hdr_stand_in(image));
            ef::vk::release_hdr_scene();
        }
        DestroyImageView(device,lutView,nullptr);
        vkDestroyImage(device,lut,nullptr);
        vkFreeMemory(device,lutMemory,nullptr);
        vkDestroyBuffer(device,staging,nullptr);
        vkFreeMemory(device,uploadMemory,nullptr);
    }
    {
        std::ifstream log(root/"ef-vulkan.log");
        const std::string lines{std::istreambuf_iterator<char>(log),{}};
        std::cout<<lines;
        CHECK(lines.find("HDR settings enabled=on")!=std::string::npos);
    }
    vkDestroySemaphore(device,rendered,nullptr);
    vkDestroySemaphore(device,acquired,nullptr);
    vkDestroyBuffer(device,pixel,nullptr);
    vkFreeMemory(device,pixelMemory,nullptr);
    vkDestroyCommandPool(device,pool,nullptr);
    DestroyDevice(device,nullptr);
    vkDestroySurfaceKHR(instance,surface,nullptr);
    vkDestroyInstance(instance,nullptr);
    DestroyWindow(window);
    std::cout<<"HDR output checked\n";
    return 0;
}
