#pragma once
#include <vulkan/vulkan.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ttl_test {
using U=std::uint32_t;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
#define VK(expr) do { auto rc=(expr); if (rc!=VK_SUCCESS) throw std::runtime_error(std::string(#expr)+" result "+std::to_string(rc)); } while (false)

struct Diagnostics {
    std::atomic<U> errors{},warnings{};
    static VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT,const VkDebugUtilsMessengerCallbackDataEXT *data,void *user) {
        auto &d=*static_cast<Diagnostics *>(user);
        if (severity>=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++d.errors;
        else ++d.warnings;
        std::cerr<<"Validation "<<(data->pMessageIdName?data->pMessageIdName:"unnamed")
                 <<" "<<(data->pMessage?data->pMessage:"")<<'\n';
        return VK_FALSE;
    }
};

struct Device {
    VkInstance instance{};
    VkDebugUtilsMessengerEXT messenger{};
    PFN_vkDestroyDebugUtilsMessengerEXT destroyMessenger{};
    VkPhysicalDevice gpu{};
    VkDevice d{};
    VkQueue queue{};
    U family{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};

    void open(Diagnostics &diagnostics) {
        const char *layer="VK_LAYER_KHRONOS_validation";
        const char *extensions[]={VK_EXT_DEBUG_UTILS_EXTENSION_NAME,VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
        const VkValidationFeatureEnableEXT sync=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
        VkValidationFeaturesEXT validation{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
        validation.enabledValidationFeatureCount=1;validation.pEnabledValidationFeatures=&sync;
        VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        debug.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debug.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|
                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debug.pfnUserCallback=Diagnostics::message;debug.pUserData=&diagnostics;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion=VK_API_VERSION_1_1;app.pApplicationName="TTL pixel test";
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        validation.pNext=&debug;
        info.pNext=&validation;info.pApplicationInfo=&app;
        info.enabledLayerCount=1;info.ppEnabledLayerNames=&layer;
        info.enabledExtensionCount=std::size(extensions);info.ppEnabledExtensionNames=extensions;
        VK(vkCreateInstance(&info,nullptr,&instance)); // Never retry without validation.
        auto create=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));
        destroyMessenger=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));
        CHECK(create && destroyMessenger);
        VK(create(instance,&debug,nullptr,&messenger));
        U count{};
        VK(vkEnumeratePhysicalDevices(instance,&count,nullptr));
        std::vector<VkPhysicalDevice> devices(count);
        VK(vkEnumeratePhysicalDevices(instance,&count,devices.data()));
        for (auto candidate:devices) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(candidate,&props);
            if (props.vendorID==0x10de && props.apiVersion>=VK_API_VERSION_1_1 &&
                props.limits.maxPerStageDescriptorSampledImages>=17 && props.limits.maxDescriptorSetSampledImages>=17) {
                gpu=candidate;
                break;
            }
        }
        CHECK(gpu);
        vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,families.data());
        family=0;
        while (family<count && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT)) ++family;
        CHECK(family<count);
        float weight=1.f;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueCount=1;q.queueFamilyIndex=family;q.pQueuePriorities=&weight;
        VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        device.queueCreateInfoCount=1;device.pQueueCreateInfos=&q;
        VK(vkCreateDevice(gpu,&device,nullptr,&d));
        vkGetDeviceQueue(d,family,0,&queue);
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.queueFamilyIndex=family;
        VK(vkCreateCommandPool(d,&cp,nullptr,&pool));
        VkCommandBufferAllocateInfo cm{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cm.commandPool=pool;cm.commandBufferCount=1;
        VK(vkAllocateCommandBuffers(d,&cm,&cmd));
    }

    VkDeviceMemory allocate(VkMemoryRequirements req,VkMemoryPropertyFlags flags) const {
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.allocationSize=req.size;
        for (U i=0;i<memory.memoryTypeCount;++i) {
            if (!(req.memoryTypeBits&(1u<<i)) || (memory.memoryTypes[i].propertyFlags&flags)!=flags) continue;
            a.memoryTypeIndex=i;
            VkDeviceMemory result{};
            VK(vkAllocateMemory(d,&a,nullptr,&result));
            return result;
        }
        throw std::runtime_error("No suitable memory type");
    }

    ~Device() {
        if (pool) vkDestroyCommandPool(d,pool,nullptr);
        if (d) vkDestroyDevice(d,nullptr);
        if (messenger) destroyMessenger(instance,messenger,nullptr);
        if (instance) vkDestroyInstance(instance,nullptr);
    }
};
}
