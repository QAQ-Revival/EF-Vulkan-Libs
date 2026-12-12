#include "shader.h"
#include "images.h"
#include "small_kernels.h"
#include "dispatch_cache.h"
#include "upload_ranges.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <atomic>
#include <mutex>
#include <thread>
#include <windows.h>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <set>
#include <utility>

namespace ef {
// Ask the game device for one unused queue so render passes never have to
// be interrupted for a compute dispatch. The game's queue indices stay put.
bool ComputeQueue::reserve(VkPhysicalDevice gpu, VkDeviceCreateInfo &ci, PFN_vkGetPhysicalDeviceQueueFamilyProperties get) {
    if (!get || !ci.queueCreateInfoCount) return false;
    u32 n=0;
    get(gpu,&n,nullptr);
    std::vector<VkQueueFamilyProperties> props(n);
    get(gpu,&n,props.data());
    infos.assign(ci.pQueueCreateInfos,ci.pQueueCreateInfos+ci.queueCreateInfoCount);
    for (unsigned pass=0;pass<2;++pass) for (u32 i=0;i<n;++i) {
        if (!(props[i].queueFlags&VK_QUEUE_COMPUTE_BIT) || (!pass && (props[i].queueFlags&VK_QUEUE_GRAPHICS_BIT))) continue;
        auto it=std::find_if(infos.begin(),infos.end(),[&](auto &x){return x.queueFamilyIndex==i;});
        if (it==infos.end()) {
            infos.push_back({VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO});
            it=infos.end()-1;
            it->queueFamilyIndex=i;
        }
        if (it->flags || it->pNext || it->queueCount>=props[i].queueCount) continue;
        if (it->queueCount) priorities.assign(it->pQueuePriorities,it->pQueuePriorities+it->queueCount);
        priorities.push_back(.5f);
        index=it->queueCount++;
        family=i;
        timestampBits=props[i].timestampValidBits;
        it->pQueuePriorities=priorities.data();
        ci.queueCreateInfoCount=u32(infos.size());
        ci.pQueueCreateInfos=infos.data();
        for (auto &q:infos) families.push_back(q.queueFamilyIndex);
        return true;
    }
    return false;
}

namespace {
#define COMPUTE_API(X) X(GetDeviceQueue) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(ResetCommandPool) X(BeginCommandBuffer) X(EndCommandBuffer) X(CreateShaderModule) X(DestroyShaderModule) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateComputePipelines) X(DestroyPipeline) \
    X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CreateBuffer) X(GetBufferMemoryRequirements) \
    X(AllocateMemory) X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(FreeMemory) X(DestroyBuffer) \
    X(CreateBufferView) X(DestroyBufferView) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdDispatch) \
    X(CmdPipelineBarrier) X(QueueSubmit) X(CreateFence) X(WaitForFences) X(ResetFences) X(DestroyFence) \
    X(CreateImage) X(GetImageMemoryRequirements) X(BindImageMemory) X(CreateImageView) X(DestroyImage) \
    X(DestroyImageView) X(CmdCopyBufferToImage) X(CmdClearColorImage) X(CmdCopyImage) X(CreateSampler) X(DestroySampler)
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
struct InputRange { std::span<const unsigned char> bytes; u32 packed{}; bool mapped{}; };
struct OutputRange { View target; size_t offset, size; u32 padded{}; };

// Preserve the number of records seen by GetDimensions and the unused
// bytes in each record, in both directions. Typed views use their VkFormat.
void copy_records(unsigned char *dst,u32 dstStride,const unsigned char *src,u32 srcStride,size_t count) {
    const auto width=std::min(dstStride,srcStride);
    for (size_t i=0;i<count;++i) {
        memcpy(dst,src,width);
        if (dstStride>width) memset(dst+width,0,dstStride-width);
        dst+=dstStride;src+=srcStride;
    }
}
VkFormat format(const Data &d) {
    static const std::map<std::string,VkFormat> map={
        {"r32_uint",VK_FORMAT_R32_UINT},{"r32_sint",VK_FORMAT_R32_SINT},{"r32_float",VK_FORMAT_R32_SFLOAT},
        {"r16_uint",VK_FORMAT_R16_UINT},{"r16_float",VK_FORMAT_R16_SFLOAT},{"r8_uint",VK_FORMAT_R8_UINT},
        {"r32g32_float",VK_FORMAT_R32G32_SFLOAT},{"r32g32_uint",VK_FORMAT_R32G32_UINT},
        {"r32g32b32_float",VK_FORMAT_R32G32B32_SFLOAT},{"r32g32b32a32_float",VK_FORMAT_R32G32B32A32_SFLOAT},
        {"r32g32b32a32_uint",VK_FORMAT_R32G32B32A32_UINT},{"r16g16b16a16_uint",VK_FORMAT_R16G16B16A16_UINT},
        {"r16g16b16a16_unorm",VK_FORMAT_R16G16B16A16_UNORM},{"r8g8b8a8_unorm",VK_FORMAT_R8G8B8A8_UNORM},
        {"r16g16b16a16_float",VK_FORMAT_R16G16B16A16_SFLOAT}
    };
    auto it=map.find(d.format);
    return it==map.end()?VK_FORMAT_UNDEFINED:it->second;
}
}

struct Kernels::Impl {
#define FIELD(fn) PFN_vk##fn fn{};
    COMPUTE_API(FIELD)
#undef FIELD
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
    using Clock=std::chrono::steady_clock;
    static uint64_t elapsed(Clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    }

    void clear_views() {
        for (auto view:views) if (view) DestroyBufferView(d,view,nullptr);
        views.clear();
    }
    void clear_buffer() {
        clear_views();
        if (mapped) UnmapMemory(d,memory);
        if (scratch) DestroyBuffer(d,scratch,nullptr);
        if (memory) FreeMemory(d,memory,nullptr);
        mapped=nullptr;scratch=nullptr;memory=nullptr;capacity=0;
    }
    void clear_sparse() {
        if (sparse.mapped) UnmapMemory(d,sparse.memory);
        if (sparse.buffer) {
            recent.invalidate(sparse.buffer);
            DestroyBuffer(d,sparse.buffer,nullptr);
        }
        if (sparse.memory) FreeMemory(d,sparse.memory,nullptr);
        sparse={};
    }
    void clear_cache() {
        cancel_prewarm();
        recent.reset();
        clear_sparse();
        paths.clear();
        reported.clear();
        for (auto &[source,k]:programs) {
            if (k.pipeline) DestroyPipeline(d,k.pipeline,nullptr);
            if (k.layout) DestroyPipelineLayout(d,k.layout,nullptr);
            if (k.pool) DestroyDescriptorPool(d,k.pool,nullptr);
            if (k.descriptors) DestroyDescriptorSetLayout(d,k.descriptors,nullptr);
        }
        programs.clear();
        for (auto &[path,input]:staticInputs) release_input(input);
        staticInputs.clear();
    }
    ~Impl() {
        if (!d) return;
        cancel_prewarm();
        if (sampler) DestroySampler(d,sampler,nullptr);
        blank={};blankUint={};discard={};
        if (pool) DestroyCommandPool(d,pool,nullptr);
        if (fence) DestroyFence(d,fence,nullptr);
        if (timestamps) destroyQueries(d,timestamps,nullptr);
        clear_cache();clear_buffer();
    }
    bool host_buffer(const VkBufferCreateInfo &bi,VkMemoryPropertyFlags preferred,
                     VkBuffer &buffer,VkDeviceMemory &allocation,unsigned char *&ptr) {
        if (CreateBuffer(d,&bi,nullptr,&buffer)!=VK_SUCCESS) return false;
        VkMemoryRequirements r{};
        GetBufferMemoryRequirements(d,buffer,&r);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=r.size;
        constexpr auto host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (u32 pass=0;pass<2;++pass) for (u32 i=0;i<properties.memoryTypeCount;++i) {
            auto flags=properties.memoryTypes[i].propertyFlags;
            if (!(r.memoryTypeBits&(1u<<i)) || (flags&host)!=host || (!pass && !(flags&preferred))) continue;
            ai.memoryTypeIndex=i;
            VkDeviceMemory result{};
            if (AllocateMemory(d,&ai,nullptr,&result)!=VK_SUCCESS) continue;
            allocation=result;
            if (BindBufferMemory(d,buffer,allocation,0)!=VK_SUCCESS ||
                MapMemory(d,allocation,0,bi.size,0,reinterpret_cast<void **>(&ptr))!=VK_SUCCESS) return false;
            return true;
        }
        return false;
    }
    bool allocate(size_t size) {
        if (size<=capacity) return true;
        if (size>512ull*1024*1024) return false;
        clear_buffer();
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=std::max<size_t>((size+65535)&~size_t(65535),1<<20);
        bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|
            VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
        if (!host_buffer(bi,VK_MEMORY_PROPERTY_HOST_CACHED_BIT,scratch,memory,mapped)) return false;
        capacity=size_t(bi.size);
        return true;
    }
    void release_input(StaticInput &input) {
        if (input.buffer) recent.invalidate(input.buffer);
        if (input.buffer) DestroyBuffer(d,input.buffer,nullptr);
        if (input.memory) FreeMemory(d,input.memory,nullptr);
        staticBytes-=input.bytes;
    }
    // Large, zero-padded SRVs (notably merged skeletons) retain their
    // full descriptor range. Refill the active prefix after a mutation.
    // The compute fence completes before the next dispatch is prepared.
    VkBuffer sparse_input(const View &v,std::span<const unsigned char> bytes) {
        if (!v.data || v.data->mapped || bytes.size()<(512u<<10) || bytes.size()>(8u<<20) ||
            v.data->zeroFrom>=v.offset+bytes.size()) return {};
        if (sparse.buffer && sparse.revision==v.data->revision && sparse.offset==v.offset &&
            sparse.length==bytes.size() && sparse.source.lock()==v.data) {
            sparse.lastUse=serial;
            ++stats.sparseHits;
            stats.sparseBytesSaved+=bytes.size();
            return sparse.buffer;
        }
        // Another binding of this dispatch still needs the earlier data.
        if (sparse.lastUse==serial) return {};
        if (bytes.size()>sparse.capacity) {
            clear_sparse();
            VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bi.size=bytes.size();bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
            if (!host_buffer(bi,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,sparse.buffer,sparse.memory,sparse.mapped)) {
                clear_sparse();
                return {};
            }
            sparse.capacity=bytes.size();
        } else recent.invalidate(sparse.buffer);
        const auto prefix=v.data->zeroFrom>v.offset?v.data->zeroFrom-v.offset:0;
        sparse.ranges.rewind();
        const auto written=sparse.ranges.put(sparse.mapped,0,sparse.capacity,bytes.first(prefix));
        sparse.source=v.data;sparse.revision=v.data->revision;
        sparse.offset=v.offset;sparse.length=bytes.size();sparse.lastUse=serial;
        ++stats.sparseUploads;
        stats.inputBytes+=written;
        if (written<bytes.size()) stats.sparseBytesSaved+=bytes.size()-written;
        return sparse.buffer;
    }
    VkBuffer resident(const View &v,std::span<const unsigned char> bytes) {
        constexpr size_t limit=128ull<<20;
        if (!v.data || v.data->file.empty() || v.offset || v.length || v.data->mapped || v.data->revision ||
            bytes.size()<(512u<<10) || bytes.size()>limit) return {};
        if (auto found=staticInputs.find(v.data->file); found!=staticInputs.end()) {
            if (found->second.bytes!=bytes.size()) return {};
            found->second.lastUse=serial;
            ++stats.staticHits;
            stats.staticBytesSaved+=bytes.size();
            return found->second.buffer;
        }
        // The previous dispatch completed at its fence. Inputs selected
        // earlier for this dispatch must live until the next fence.
        while (staticBytes+bytes.size()>limit) {
            auto oldest=std::min_element(staticInputs.begin(),staticInputs.end(),
                [](const auto &a,const auto &b){return a.second.lastUse<b.second.lastUse;});
            if (oldest==staticInputs.end() || oldest->second.lastUse==serial) return {};
            release_input(oldest->second);
            staticInputs.erase(oldest);
        }
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=bytes.size();bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        auto &input=staticInputs[v.data->file];
        unsigned char *ptr{};
        if (!host_buffer(bi,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,input.buffer,input.memory,ptr)) {
            release_input(input);
            staticInputs.erase(v.data->file);
            return {};
        }
        memcpy(ptr,bytes.data(),bytes.size());
        UnmapMemory(d,input.memory);
        input.bytes=bytes.size();
        input.lastUse=serial;
        staticBytes+=bytes.size();
        ++stats.staticUploads;
        return input.buffer;
    }
#include "image_upload.inl"
    bool create(Kernel &k,const std::string &source,bool background) {
        k.small=recognize_kernel(source);
        std::string error;
        const auto compiling=Clock::now();
        auto words=compile_hlsl(source,VK_SHADER_STAGE_COMPUTE_BIT,error);
        if (!background) {stats.compileNs+=elapsed(compiling);++stats.compiled;}
        if (words.empty()) {
            k.error=error.substr(0,250);
            return false;
        }
        k.slots=reflect(words);
        std::vector<VkDescriptorSetLayoutBinding> entries;
        std::map<VkDescriptorType,u32> counts;
        for (auto &r:k.slots.bindings) {
            if (r.set!=0 || r.binding>=240 || std::any_of(entries.begin(),entries.end(),[&](auto &e){return e.binding==r.binding;})) return false;
            switch(r.type) {
            case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
            case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE: case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: case VK_DESCRIPTOR_TYPE_SAMPLER:
            case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER: case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER: break;
            default:return false;
            }
            entries.push_back({r.binding,r.type,1,VK_SHADER_STAGE_COMPUTE_BIT});
            ++counts[r.type];
        }
        VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        di.bindingCount=u32(entries.size());di.pBindings=entries.data();
        if (CreateDescriptorSetLayout(d,&di,nullptr,&k.descriptors)!=VK_SUCCESS) return false;
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount=1;li.pSetLayouts=&k.descriptors;
        if (CreatePipelineLayout(d,&li,nullptr,&k.layout)!=VK_SUCCESS) return false;
        std::vector<VkDescriptorPoolSize> sizes;
        for (auto &[type,n]:counts) sizes.push_back({type,n});
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=1;pi.poolSizeCount=u32(sizes.size());pi.pPoolSizes=sizes.data();
        if (CreateDescriptorPool(d,&pi,nullptr,&k.pool)!=VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        si.descriptorSetCount=1;si.pSetLayouts=&k.descriptors;si.descriptorPool=k.pool;
        if (AllocateDescriptorSets(d,&si,&k.set)!=VK_SUCCESS) return false;
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize=words.size()*4;mi.pCode=words.data();
        VkShaderModule module;
        if (CreateShaderModule(d,&mi,nullptr,&module)!=VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main"};
        ci.layout=k.layout;
        const auto building=Clock::now();
        auto result=CreateComputePipelines(d,nullptr,1,&ci,nullptr,&k.pipeline);
        if (!background) stats.pipelineNs+=elapsed(building);
        DestroyShaderModule(d,module,nullptr);
        return result==VK_SUCCESS;
    }
    Kernel &program(std::string source,bool background) {
        // Node addresses survive rehash. Keep the registry lock out of
        // HLSL and driver compilation. Only matching programs wait for one
        // another, and only the render thread submits work or updates sets.
        std::unique_lock lock(programMutex);
        auto [entry,added]=programs.try_emplace(std::move(source));
        auto &k=entry->second;
        const auto &code=entry->first;
        lock.unlock();
        if (!background && !added) ++stats.shared;
        std::call_once(k.initialize,[&] {
            const auto start=Clock::now();
            try {
                if (!create(k,code,background) && k.error.empty()) k.error="pipeline creation failed";
            } catch (...) { k.error="shader compilation failed"; }
            if (background) {
                if (k.pipeline) ++precompiled;
                backgroundNs+=elapsed(start);
            }
        });
        return k;
    }
    void cancel_prewarm() {
        if (worker.joinable()) {
            worker.request_stop();
            worker.join();
        }
    }
    void warm(std::vector<std::filesystem::path> files) {
        cancel_prewarm();
        if (files.empty()) return;
        worker=std::jthread([this,files=std::move(files)](std::stop_token stop){
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            for (const auto &file:files) {
                if (stop.stop_requested()) break;
                try {
                    std::string source;
                    if (include_file(file,source,0) && !stop.stop_requested()) program(std::move(source),true);
                } catch (...) { break; }
            }
        });
    }
    bool dispatch(const std::filesystem::path &path,Compute &cs) {
        if (lost || !queue || path.empty()) return false;
        for (auto n:cs.groups) if (n>65535) return false;
        auto [it,created]=paths.try_emplace(path);
        if (created) {
            const auto firstUse=Clock::now();
            std::string source;
            if (!include_file(path,source,0)) {
                *log<<"Could not read compute shader "<<path.filename().string()<<std::endl;
                return false;
            }
            auto &compiled=program(std::move(source),false);
            stats.firstUseNs+=elapsed(firstUse);
            if (!compiled.pipeline) {
                *log<<"Could not make compute pipeline "<<path.filename().string()<<" "<<compiled.error<<std::endl;
                return false;
            }
            it->second=&compiled;
        }
        if (!it->second || !it->second->pipeline) return false;
        auto &k=*it->second;
        if (k.small!=SmallKernel::None && run_small(k.small,cs)) {++stats.small;return true;}
        const auto &bindings=k.slots.bindings;
        std::vector<VkDescriptorImageInfo> images(bindings.size());
        for (size_t i=0;i<bindings.size();++i)
            if (texture_type(bindings[i].type) && !image_binding(bindings[i],cs,images[i])) {
                if (reported.emplace(path,bindings[i].binding).second)
                    *log<<"Image binding failed: "<<path.filename().string()<<" "<<bindings[i].binding<<std::endl;
                return false;
            }
        std::vector<VkDescriptorBufferInfo> infos;
        std::vector<InputRange> inputs;
        std::vector<OutputRange> outputs;
        ++serial;
        size_t cursor=0;
        for (auto &r:bindings) {
            if (texture_type(r.type)) {infos.emplace_back();inputs.emplace_back();continue;}
            View v;
            if (r.binding>=192 && r.binding<208) v=cs.uav[r.binding-192];
            else if (r.binding>=32 && r.binding<160) v=cs.inputs[r.binding-32];
            else if (r.binding<16) v=cs.cb[r.binding];
            else return false;
            auto data=r.binding==15?std::span<const unsigned char>(reinterpret_cast<const unsigned char *>(cs.params.data()),sizeof(cs.params)):v.read();
            if (r.binding>=192 && (data.empty() || v.data->mapped)) return false;
            // A constant block can occupy a small window in a much larger
            // resource. A separate SRV of that resource still sees its full range.
            if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.size && data.size()>r.size) {
                stats.trimmedBytes+=data.size()-r.size;
                data=data.first(r.size);
            }
            size_t length=std::max<size_t>(data.size(),r.size);
            u32 packed=0;
            if (r.packedStride && v.data && v.data->stride==r.packedStride && data.size()>=r.packedStride) {
                packed=r.packedStride;
                length=data.size()/packed*r.stride;
                ++stats.repacked;
            }
            if (!length) length=std::max<size_t>(16,r.stride);
            if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && length>65536) return false;
            if (!packed && r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && r.binding>=32 && r.binding<160 &&
                length==data.size()) {
                auto buffer=resident(v,data);
                if (!buffer) buffer=sparse_input(v,data);
                if (buffer) {
                    infos.push_back({buffer,0,length});
                    inputs.emplace_back();
                    continue;
                }
            }
            infos.push_back({nullptr,cursor,length});
            inputs.push_back({data,packed,v.data && v.data->mapped});
            stats.inputBytes+=data.size();
            if (r.binding>=192) outputs.push_back({v,cursor,data.size(),packed?r.stride:0});
            cursor+=(length+255)&~size_t(255);
        }
        if (cursor && !allocate(cursor)) return false;
        clear_views();
        views.resize(bindings.size());
        std::vector<VkWriteDescriptorSet> writes;
        for (size_t i=0;i<bindings.size();++i) {
            auto &r=bindings[i];
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet=k.set;w.dstBinding=r.binding;w.descriptorCount=1;w.descriptorType=r.type;
            if (texture_type(r.type)) {
                w.pImageInfo=&images[i];writes.push_back(w);continue;
            }
            auto &info=infos[i];
            if (info.buffer) {
                w.pBufferInfo=&info;
                writes.push_back(w);
                continue;
            }
            info.buffer=scratch;
            auto *dst=mapped+info.offset;
            const auto &[bytes,packed,deviceMapped]=inputs[i];
            if (packed) copy_records(dst,r.stride,bytes.data(),packed,bytes.size()/packed);
            else {
                if (deviceMapped && !bytes.empty()) copy_mapped(dst,bytes.data(),bytes.size());
                else if (!bytes.empty()) memcpy(dst,bytes.data(),bytes.size());
                if (info.range>bytes.size()) memset(dst+bytes.size(),0,info.range-bytes.size());
            }
            if (r.type==VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER || r.type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER) {
                if (r.binding<32 || (r.binding>=160 && r.binding<192)) return false;
                const auto &v=r.binding>=192?cs.uav[r.binding-192]:cs.inputs[r.binding-32];
                if (!v.data) return false;
                VkBufferViewCreateInfo vi{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO};
                vi.buffer=scratch;vi.offset=info.offset;vi.range=info.range;
                vi.format=format(*v.data);
                if (r.uintImage && vi.format==VK_FORMAT_R32_SFLOAT) vi.format=VK_FORMAT_R32_UINT;
                if (r.uintImage && vi.format==VK_FORMAT_R32G32B32A32_SFLOAT) vi.format=VK_FORMAT_R32G32B32A32_UINT;
                if (!r.uintImage && vi.format==VK_FORMAT_R32_UINT) vi.format=VK_FORMAT_R32_SFLOAT;
                if (!r.uintImage && vi.format==VK_FORMAT_R32G32B32A32_UINT) vi.format=VK_FORMAT_R32G32B32A32_SFLOAT;
                if (vi.format==VK_FORMAT_UNDEFINED || CreateBufferView(d,&vi,nullptr,&views[i])!=VK_SUCCESS) return false;
                w.pTexelBufferView=&views[i];
            } else w.pBufferInfo=&info;
            writes.push_back(w);
        }
        const bool remember=k.slots.replayable && outputs.size()==1 && cursor<=(1u<<20);
        bool reused=false;
        if (remember) {
            const auto output=std::find_if(bindings.begin(),bindings.end(),[](const auto &b){return b.binding>=192;});
            ++stats.comparisons;
            reused=recent.prepare(k.pipeline,cs.groups,infos,scratch,mapped,cursor,output-bindings.begin());
        }
        if (reused) ++stats.replays;
        else {
            if (!submit(k,cs,writes)) return false;
            if (remember) recent.complete(k.pipeline,mapped);
        }
        if (outputs.empty()) return true;
        const auto readback=Clock::now();
        for (auto &o:outputs) {
            auto dst=o.target.write();
            if (dst.size()!=o.size) return false;
            if (o.padded) {
                const auto stride=o.target.data->stride;
                copy_records(dst.data(),stride,mapped+o.offset,o.padded,o.size/stride);
            } else memcpy(dst.data(),mapped+o.offset,o.size);
            stats.readbackBytes+=o.size;
        }
        stats.readbackNs+=elapsed(readback);
        return true;
    }
    void setup_timestamps(PFN_vkGetDeviceProcAddr get,const ComputeQueue &info) {
        if (!info.timestampBits || info.timestampBits>64 || !(info.timestampPeriod>0)) return;
        auto create=reinterpret_cast<PFN_vkCreateQueryPool>(get(d,"vkCreateQueryPool"));
        destroyQueries=reinterpret_cast<PFN_vkDestroyQueryPool>(get(d,"vkDestroyQueryPool"));
        resetQueries=reinterpret_cast<PFN_vkCmdResetQueryPool>(get(d,"vkCmdResetQueryPool"));
        stamp=reinterpret_cast<PFN_vkCmdWriteTimestamp>(get(d,"vkCmdWriteTimestamp"));
        queryResults=reinterpret_cast<PFN_vkGetQueryPoolResults>(get(d,"vkGetQueryPoolResults"));
        if (!create || !destroyQueries || !resetQueries || !stamp || !queryResults) return;
        VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        ci.queryType=VK_QUERY_TYPE_TIMESTAMP;ci.queryCount=2;
        if (create(d,&ci,nullptr,&timestamps)!=VK_SUCCESS) {timestamps={};return;}
        timestampMask=UINT64_MAX>>(64-info.timestampBits);
        nsPerTick=info.timestampPeriod;
    }
    bool submit(Kernel &k,const Compute &cs,const std::vector<VkWriteDescriptorSet> &writes) {
        UpdateDescriptorSets(d,u32(writes.size()),writes.data(),0,nullptr);
        if (!begin()) return false;
        CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.pipeline);
        CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,k.layout,0,1,&k.set,0,nullptr);
        const bool sample=timestamps && (k.dispatches++%64)==0;
        if (sample) {
            resetQueries(cmd,timestamps,0,2);
            stamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,timestamps,0);
        }
        CmdDispatch(cmd,cs.groups[0],cs.groups[1],cs.groups[2]);
        if (sample) stamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamps,1);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT|VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        const auto previousWait=stats.waitNs;
        if (!finish(stats.waitNs)) return false;
        if (sample) {
            // The normal readback fence has already completed. Never wait
            // again for profiling, or touch the game's query pools.
            uint64_t ticks[2]{};
            if (queryResults(d,timestamps,0,2,sizeof(ticks),ticks,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT)==VK_SUCCESS) {
                ++stats.samples;
                stats.sampledWaitNs+=stats.waitNs-previousWait;
                stats.sampledGpuNs+=double((ticks[1]-ticks[0])&timestampMask)*nsPerTick;
            }
        }
        ++stats.dispatches;
        return true;
    }
};
Kernels::Kernels()=default;
Kernels::~Kernels()=default;
void Kernels::stop() {context.reset();}
void Kernels::reload() {if(context) context->clear_cache();}
void Kernels::prewarm(std::vector<std::filesystem::path> files) {
    if (context) {
        try {context->warm(std::move(files));}
        catch (const std::system_error &) { *context->log<<"Compiling shaders on first use"<<std::endl; }
    }
}
void Kernels::finish_prewarm() {
    if (context && context->worker.joinable()) context->worker.join();
}
ComputeStats Kernels::take_stats() {
    if (!context) return {};
    auto result=std::exchange(context->stats,ComputeStats{});
    result.precompiled=context->precompiled.exchange(0);
    result.backgroundNs=context->backgroundNs.exchange(0);
    return result;
}
void Kernels::start(VkDevice device,const VkPhysicalDeviceMemoryProperties &memory,const ComputeQueue &queue,
        PFN_vkGetDeviceProcAddr get,std::ostream &log) {
    stop();
    if (queue.family==UINT32_MAX || !get) return;
    auto p=std::make_unique<Impl>();
#define GET(fn) p->fn=reinterpret_cast<PFN_vk##fn>(get(device,"vk" #fn)); if (!p->fn) return;
    COMPUTE_API(GET)
#undef GET
    p->d=device;p->properties=memory;p->log=&log;p->families=queue.families;
    p->GetDeviceQueue(device,queue.family,queue.index,&p->queue);
    VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    ci.queueFamilyIndex=queue.family;
    if (p->CreateCommandPool(device,&ci,nullptr,&p->pool)!=VK_SUCCESS) return;
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandBufferCount=1;ai.commandPool=p->pool;
    if (p->AllocateCommandBuffers(device,&ai,&p->cmd)!=VK_SUCCESS) return;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (p->CreateFence(device,&fi,nullptr,&p->fence)!=VK_SUCCESS) return;
    p->setup_timestamps(get,queue);
    context=std::move(p);
}
bool Kernels::execute(const std::filesystem::path &path,Compute &cs) {
    return context && context->dispatch(path,cs);
}
std::shared_ptr<Texture> Kernels::image(const View &source) {
    return context && source.data?context->ensure_image(source.data,false):nullptr;
}
}
