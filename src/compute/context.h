#pragma once
#include "kernels.h"
#include "dispatch_cache.h"
#include "file_textures.h"
#include "efmi/small_kernels.h"
#include "shader/shader.h"
#include "vulkan/resources/images.h"
#include "vulkan/resources/upload_ranges.h"
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace ef {
#define EF_COMPUTE_API(X) X(GetDeviceQueue) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(ResetCommandPool) X(BeginCommandBuffer) X(EndCommandBuffer) X(CreateShaderModule) X(DestroyShaderModule) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateComputePipelines) X(DestroyPipeline) \
    X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CreateBuffer) X(GetBufferMemoryRequirements) \
    X(AllocateMemory) X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(FreeMemory) X(DestroyBuffer) \
    X(CreateBufferView) X(DestroyBufferView) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdDispatch) \
    X(CmdPipelineBarrier) X(QueueSubmit) X(CreateFence) X(WaitForFences) X(ResetFences) X(DestroyFence) \
    X(CreateImage) X(GetImageMemoryRequirements) X(BindImageMemory) X(CreateImageView) X(DestroyImage) \
    X(DestroyImageView) X(CmdCopyBufferToImage) X(CmdClearColorImage) X(CmdCopyImage) X(CreateSampler) X(DestroySampler)

struct Kernels::Impl {
#define FIELD(fn) PFN_vk##fn fn{};
    EF_COMPUTE_API(FIELD)
#undef FIELD
    struct Kernel {
        std::once_flag initialize;
        std::string error;
        SmallKernel small=SmallKernel::None;
        VkPipeline pipeline{};
        VkPipelineLayout layout{};
        VkDescriptorSetLayout descriptors{};
        VkDescriptorPool pool{};
        VkDescriptorSet set{};
        Interface slots;
        u32 dispatches{};
    };
    VkDevice d{};
    VkPhysicalDeviceMemoryProperties properties{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    VkQueryPool timestamps{};
    PFN_vkDestroyQueryPool destroyQueries{};
    PFN_vkCmdResetQueryPool resetQueries{};
    PFN_vkCmdWriteTimestamp stamp{};
    PFN_vkGetQueryPoolResults queryResults{};
    uint64_t timestampMask{};
    double nsPerTick{};
    VkBuffer scratch{};
    VkDeviceMemory memory{};
    unsigned char *mapped{};
    size_t capacity{};
    struct StaticInput {
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        size_t bytes{};
        uint64_t lastUse{};
    };
    std::map<std::filesystem::path,StaticInput> staticInputs;
    struct SparseInput {
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        unsigned char *mapped{};
        size_t capacity{},offset{},length{};
        UploadRanges ranges;
        std::weak_ptr<Data> source;
        uint64_t revision{},lastUse{};
    } sparse;
    size_t staticBytes{};
    uint64_t serial{};
    std::vector<VkBufferView> views;
    // A path resolves once per reload. Identical expanded source across
    // different Mods can share one compiled kernel on this device.
    std::map<std::filesystem::path,Kernel *> paths;
    std::unordered_map<std::string,Kernel> programs;
    std::mutex programMutex;
    std::jthread worker;
    std::atomic_uint64_t precompiled{},backgroundNs{};
    std::ostream *log{};
    std::vector<u32> families;
    View blank,blankUint,discard;
    std::set<std::pair<std::filesystem::path,u32>> reported;
    VkSampler sampler{};
    bool lost{};
    ComputeStats stats;
    DispatchCache recent;
    FileTextures files;
    using Clock=std::chrono::steady_clock;
    static uint64_t elapsed(Clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    }

    void clear_cache();
    ~Impl();
    void setup_timestamps(PFN_vkGetDeviceProcAddr get,const ComputeQueue &info);
    void clear_views();
    void clear_buffer();
    void clear_sparse();
    bool host_buffer(const VkBufferCreateInfo &bi,VkMemoryPropertyFlags preferred,
                     VkBuffer &buffer,VkDeviceMemory &allocation,unsigned char *&ptr);
    bool allocate(size_t size);
    void release_input(StaticInput &input);
    VkBuffer sparse_input(const View &v,std::span<const unsigned char> bytes);
    VkBuffer resident(const View &v,std::span<const unsigned char> bytes);
    static bool include_file(const std::filesystem::path &path,std::string &out,unsigned nesting);
    bool create(Kernel &k,const std::string &source,bool background);
    Kernel &program(std::string source,bool background);
    void cancel_prewarm();
    void warm(std::vector<std::filesystem::path> files);
    std::shared_ptr<Texture> ensure_image(std::shared_ptr<Data> data,bool write);
    bool image_binding(const Register &r,Compute &cs,VkDescriptorImageInfo &image);
    bool dispatch(const std::filesystem::path &path,Compute &cs);
    bool begin();
    bool finish(uint64_t &waitNs);
    bool submit(Kernel &k,const Compute &cs,const std::vector<VkWriteDescriptorSet> &writes);
};
} // namespace ef
