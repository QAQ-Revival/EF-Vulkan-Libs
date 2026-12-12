// Vulkan-only implementation. Only the Vulkan loader's public procedure
// lookups are decorated. All device calls dispatch through the loader.
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <Xinput.h>
#include <vulkan/vulkan.h>
#include <MinHook.h>
#include "rules.h"
#include "shader.h"
#include "images.h"
#include "activity.h"
#include "frame_clock.h"
#include "frame_trace.h"
#include "index_uploads.h"
#include "depth_probe.h"
#include "pose_sample.h"
#include "mesh_cache.h"
#include "text_shader.h"
#include "upload_ranges.h"
#include "patch.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <deque>
#include <fstream>
#include <map>
#include <sstream>
#include <utility>
#include <mutex>
#include <shared_mutex>

namespace {
using ef::u32;
namespace fs = std::filesystem;
#define BASE_API(X) X(CreateDevice) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(CreateBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(BindBufferMemory) X(MapMemory) \
    X(UnmapMemory) X(FreeMemory) X(DestroyBuffer) X(DestroyDevice) X(BeginCommandBuffer) X(FreeCommandBuffers) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdDrawIndexed) X(QueuePresentKHR) \
    X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdBindPipeline) \
    X(ResetCommandPool) X(DestroyDescriptorPool) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreateDescriptorPool) X(ResetDescriptorPool) \
    X(AllocateDescriptorSets) X(FreeDescriptorSets) X(UpdateDescriptorSets) X(CmdBindDescriptorSets) \
    X(CreateImage) X(CreateImageView) X(DestroyImage) X(DestroyImageView) X(CmdCopyBufferToImage) X(CmdCopyBuffer) \
    X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(GetDeviceQueue) X(GetDeviceQueue2) \
    X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) X(CreateSampler) X(DestroySampler) \
    X(CreateCommandPool) X(CmdBeginRenderPass) X(CmdEndRenderPass) X(EndCommandBuffer) X(CmdDraw) X(QueueSubmit) \
    X(CreateSemaphore) X(DestroySemaphore) X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences)
struct Loader {
    PFN_vkGetInstanceProcAddr instance;
    PFN_vkGetDeviceProcAddr device;
#define FIELD(fn) PFN_vk##fn fn;
    BASE_API(FIELD)
#undef FIELD
} api{};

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
    bool gpuWritable{},transferDst{};
    std::map<std::pair<VkDeviceSize,size_t>,Signature> regions;
};
struct Timing {
    uint64_t ns{};
    struct Measure {
        Timing &t;
        std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
        ~Measure(){ t.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count(); }
    };
    double per(u32 n) {return double(std::exchange(ns,0ull))/(std::max(1u,n)*1e6);}
};
struct Mapping { const unsigned char *data; VkDeviceSize offset, size; };
struct Bound { VkBuffer buffer; VkDeviceSize offset; };
struct IndexWrite {
    enum Kind { Copy,Update,Fill } kind;
    VkBuffer dst;
    uint64_t serial;
    VkDeviceSize offset,length;
    VkBuffer src{};
    uint64_t sourceSerial{};
    VkDeviceSize sourceOffset{};
    std::shared_ptr<const ef::Bytes> data;
    u32 pattern{};
};
struct PendingIndices {
    uint64_t serial;
    std::shared_ptr<const ef::IndexUploads> base;
    std::shared_ptr<ef::IndexUploads> bytes;
};
using IndexBatch=std::unordered_map<VkBuffer,PendingIndices>;
struct IndexCommands {
    std::vector<IndexWrite> writes;
    IndexBatch local;
    size_t applied{};
};
#include "recording.inl"
#include "present_types.inl"
#include "descriptor_types.inl"
struct State {
    u32 indexed{};
    std::unique_ptr<IndexCommands> indices;
    uint64_t lastScript{};
    ef::SampledDepth depth;
    struct InstanceCheck { ef::View window;u32 hash,digest; };
    std::vector<InstanceCheck> instances;
    std::shared_ptr<Framebuffer> framebuffer;
    PassTargets dynamicTargets;
    std::array<VkImageView,9> dynamicViews{};
    VkExtent2D dynamicExtent{};
    std::array<UseSet,8> sets;
    VkPipeline pipeline{};
    Bound ib{};
    VkIndexType type{};
    std::array<Bound, 16> vb{};
    std::array<VkDeviceSize,16> sizes{},strides{};
    std::array<bool,16> sized{},dynamicStride{};
    VkDeviceSize indexSize{};
    bool dynamicBindings{};
    PFN_vkCmdBindIndexBuffer2 bindIndex2{};
    PFN_vkCmdBindVertexBuffers2 bindVertices2{};
};
struct Layout {
    PassTargets targets;
    bool depthTest{},depthWrite{},stencil{};
    u32 dynamicDepth{};
    VkCompareOp depthCompare{};
    std::array<u32,128> materialFormats{};
    ef::Interface vs,ps;
    std::shared_ptr<PipelineLayout> layout;
    VkPipeline wide{};
    u32 blendOffset=UINT32_MAX;
    VkPipeline fx{},wideFx{};
    std::array<u32, 16> stride{};
    std::array<bool,16> perVertex{};
    bool dynamicStride{};
    bool fixed = true;
};
struct Upload {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    size_t bytes{};
    std::map<std::tuple<size_t,u32,u32>,std::pair<u32,u32>> bounds;
};

struct Runtime {
    std::shared_mutex guard;
    VkDevice device{};
    VkPhysicalDeviceMemoryProperties memory{};
    ef::Scripts scripts;
    ef::Activity activity;
    ef::Kernels kernels;
    std::map<fs::path, std::shared_ptr<Upload>> uploads;
    ef::MeshCache<Upload> meshes;
    std::unordered_map<VkBuffer, Region> buffers;
    std::unordered_map<VkDeviceMemory, Mapping> mapped;
    std::unordered_map<VkCommandBuffer, State> commands;
    std::unordered_map<VkCommandBuffer,Recording> recordings;
    std::atomic_uint64_t scripted{},fallback{};
    std::chrono::steady_clock::time_point saved;
    u32 windowW=1,windowH=1;
    std::unordered_map<VkCommandBuffer, VkCommandPool> pools;
    std::unordered_map<VkPipeline, Layout> pipelines;
    DescriptorState desc;
    VkDescriptorSetLayout fxLayout{};
    u32 maxSets{};
    ef::View transparent,opaque;
    u32 patched{},patchFailed{};
    std::unordered_map<VkSwapchainKHR,Surface> surfaces;
    std::unordered_map<VkQueue,u32> queues;
    std::vector<VkQueueFamilyProperties> families;
    uint64_t painted{},menuRecordings{},menuReplays{};
    std::atomic_bool reloadUI{};
    uint64_t nextResource{};
    u32 frame=1,lastFrame=1;
    uint64_t hashBytes{},streamBytes{},constantBytes{},storageBytes{},lastCoreNs{},reusedZeros{};
    std::atomic_uint sampleStart{};
    u32 checkedWindows{},changedWindows{},unavailableWindows{};
    std::map<std::string,std::array<u32,2>> samples;
    struct KernelTime {uint64_t ns{};u32 calls{};};
    std::map<std::string,KernelTime> costs;
    std::unordered_map<std::string,u32> reasons;
    uint64_t cacheHits{},aliasBindings{},sharedConstants{};
    uint64_t setsBuilt{},setsReused{},effectsBuilt{},effectsReused{};
    Timing hashCost,scriptCost,bindCost,gpuCost,uiCost,menuCost;
    Timing lockWait,graphicsSetup,patchCost,textureHashCost;
    uint64_t textureHashBytes{},gameImagesRead{};
    uint64_t lockStalls{},longestLockNs{};
    std::unordered_map<VkPipelineLayout,std::shared_ptr<PipelineLayout>> layouts;
    std::atomic_uint64_t draws{}, tested{}, skipped{}, replaced{}, unavailable{}, presents{};
    std::atomic_uint64_t unmapped{};
    fs::path base;
    std::ofstream log;
    std::chrono::steady_clock::time_point last;
    std::chrono::steady_clock::time_point started;
    ef::FrameClock clock;
    ef::FrameTrace transitions;
    ef::FrameTimes frameTimes;
    ef::MenuKey slash;
    uint64_t lastKeySample{};
    u32 traceMenu{};
    bool reloadKey{}, paintedOnce{},replayedOnce{};
};
Runtime *rt;
std::atomic<VkDevice> active{};
std::atomic_bool track_meshes{};

void reset_recording(VkCommandBuffer cmd, bool free) {
    auto it=rt->recordings.find(cmd);
    if (it==rt->recordings.end()) return;
    for (auto pool:it->second.descriptors) api.DestroyDescriptorPool(rt->device,pool,nullptr);
    it->second.descriptors.clear();
    it->second.setPools.clear();
    it->second.effects={};
    it->second.scratch.clear();
    it->second.pins.clear();
    it->second.snapshots.clear();
    for (auto &p:it->second.pages) {
        if (free) {
            api.UnmapMemory(rt->device,p.memory);
            api.DestroyBuffer(rt->device,p.buffer,nullptr);
            api.FreeMemory(rt->device,p.memory,nullptr);
        } else {
            p.ranges.rewind();
            p.used=0;
        }
    }
    if (free) rt->recordings.erase(it);
}

Bound stream(VkCommandBuffer cmd,std::span<const unsigned char> data,size_t minimum=0) {
    if (data.empty() && !minimum) return {};
    auto &pages=rt->recordings[cmd].pages;
    const size_t size=(std::max(minimum,data.size())+255)&~size_t(255);
    auto put=[&](Page &p) {
        Bound b{p.buffer,p.used};
        const auto written=p.ranges.put(p.ptr,p.used,size,data);
        rt->streamBytes+=written;
        rt->reusedZeros+=size-written;
        p.used+=size;
        return b;
    };
    for (auto &p:pages) if (size<=p.capacity-p.used) return put(p);
    Page p;
    p.capacity=std::max<size_t>(size,1024*1024);
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=p.capacity;
    info.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    auto d=rt->device;
    if (api.CreateBuffer(d,&info,nullptr,&p.buffer)!=VK_SUCCESS) return {};
    VkMemoryRequirements r;
    api.GetBufferMemoryRequirements(d,p.buffer,&r);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=r.size;
    constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (u32 i=0;i<rt->memory.memoryTypeCount;++i) {
        if (!(r.memoryTypeBits & (1u<<i)) || (rt->memory.memoryTypes[i].propertyFlags&flags)!=flags) continue;
        ai.memoryTypeIndex=i;
        if (api.AllocateMemory(d,&ai,nullptr,&p.memory)!=VK_SUCCESS) continue;
        if (api.BindBufferMemory(d,p.buffer,p.memory,0)!=VK_SUCCESS ||
            api.MapMemory(d,p.memory,0,p.capacity,0,reinterpret_cast<void **>(&p.ptr))!=VK_SUCCESS) break;
        pages.push_back(p);
        return put(pages.back());
    }
    api.DestroyBuffer(d,p.buffer,nullptr);
    if (p.memory) api.FreeMemory(d,p.memory,nullptr);
    return {};
}

Bound snapshot(VkCommandBuffer cmd,const ef::View &v,size_t minimum=0) {
    const auto bytes=v.read();
    if (!v.data || bytes.empty()) return {};
    if (v.data->mapped || bytes.size()<4096) return stream(cmd,bytes,minimum);
    auto &record=rt->recordings[cmd];
    auto key=std::make_tuple(v.data.get(),v.data->revision,v.offset,bytes.size(),minimum);
    if (auto found=record.snapshots.find(key);found!=record.snapshots.end() && !found->second.source.expired()) {
        ++rt->cacheHits;
        return found->second.bound;
    }
    const auto end=v.data->zeroFrom;
    const auto active=end>v.offset?std::min(bytes.size(),end-v.offset):0;
    auto bound=stream(cmd,bytes.first(active),std::max(minimum,bytes.size()));
    if (bound.buffer) {
        record.snapshots[key]={v.data,bound};
    }
    return bound;
}

std::span<const unsigned char> mapped_bytes(Bound b,VkDeviceSize bytes=VK_WHOLE_SIZE) {
    auto it=rt->buffers.find(b.buffer);
    if (it==rt->buffers.end() || b.offset>=it->second.size) return {};
    const auto &buffer=it->second;
    auto memory=rt->mapped.find(buffer.memory);
    if (memory==rt->mapped.end())
        return buffer.uploaded?buffer.uploaded->read(b.offset,std::min(bytes,buffer.size-b.offset)):
            std::span<const unsigned char>{};
    auto &m=memory->second;
    if (buffer.offset+b.offset<m.offset) return {};
    auto pos=buffer.offset+b.offset-m.offset;
    if (pos>=m.size) return {};
    auto size=std::min({bytes,buffer.size-b.offset,m.size-pos});
    return {m.data+pos,size_t(size)};
}

void log_frame() {
    using namespace std::chrono;
    const auto now = steady_clock::now();
    if (now - rt->last < seconds(10)) return;
    auto frames=rt->frame-rt->lastFrame;
    rt->lastFrame=rt->frame;
    const auto secondsElapsed=duration<double>(now-rt->last).count();
    const auto presented=rt->presents.exchange(0);
    const auto [median,p95,p99]=rt->frameTimes.report();
    rt->log<<"game fps="<<frames/secondsElapsed<<" presents/s="<<presented/secondsElapsed
           <<" game frame ms p50="<<median<<" p95="<<p95<<" p99="<<p99<<std::endl;
    rt->log<<"game frames="<<frames<<" clock="<<(rt->clock.markerSeen?"reflex":rt->clock.submitSeen?"submit":"present")
           <<" seconds="<<secondsElapsed
           <<" ms/frame hash="<<rt->hashCost.per(frames)<<" script="<<rt->scriptCost.per(frames)
           <<" binding="<<rt->bindCost.per(frames)<<" shader(included)="<<rt->gpuCost.per(frames)
           <<" UI="<<rt->uiCost.per(frames)<<" hashKB="<<std::exchange(rt->hashBytes,0ull)/1024/std::max(1u,frames)
           <<" uploadKB="<<std::exchange(rt->streamBytes,0ull)/1024/std::max(1u,frames)
           <<" constantKB="<<std::exchange(rt->constantBytes,0ull)/1024/std::max(1u,frames)
           <<" storageKB="<<std::exchange(rt->storageBytes,0ull)/1024/std::max(1u,frames)
           <<" reusedZeroKB="<<std::exchange(rt->reusedZeros,0ull)/1024/std::max(1u,frames)
           <<" menus="<<std::exchange(rt->painted,0ull)<<" menuCPU="<<rt->menuCost.per(frames)
           <<" recorded="<<std::exchange(rt->menuRecordings,0ull)<<" replayed="<<std::exchange(rt->menuReplays,0ull)<<std::endl;
    rt->last = now;
    rt->log << "scripts=" << rt->scripted.exchange(0) << " fallback="<<rt->fallback.exchange(0)
        <<" dispatches="<<rt->scripts.stats().dispatches<<" errors="<<rt->scripts.stats().errors<<" ";
    rt->log << "unavailableTextures="<<rt->scripts.stats().missingTextures<<" presents=" << presented << " indexed=" << rt->draws.exchange(0)
        << " hashed=" << rt->tested.exchange(0) << " skipped=" << rt->skipped.exchange(0)
        << " replaced=" << rt->replaced.exchange(0) << " unavailable=" << rt->unavailable.exchange(0)
        << " unmapped=" << rt->unmapped.exchange(0) << std::endl;
    rt->log<<rt->scripts.diagnostics(5);
    const auto compute=rt->kernels.take_stats();
    const auto perFrame=1.0/std::max(1u,frames);
    if (compute.compiled || compute.shared || compute.precompiled || compute.decoded || rt->graphicsSetup.ns) {
        rt->log<<"setup interval ms HLSL="<<compute.compileNs/1e6<<" compiled="<<compute.compiled
               <<" shared="<<compute.shared<<" computePipelines="<<compute.pipelineNs/1e6
               <<" firstUse="<<compute.firstUseNs/1e6<<" precompiled="<<compute.precompiled
               <<" background="<<compute.backgroundNs/1e6
               <<" graphicsSetup="<<rt->graphicsSetup.per(1)<<" patch(included)="<<rt->patchCost.per(1)
               <<" textureDecode="<<compute.decodeNs/1e6<<" images="<<compute.decoded<<std::endl;
    }
    rt->log<<"draw lock waits="<<std::exchange(rt->lockStalls,0ull)<<" ms/frame="<<rt->lockWait.per(frames)
           <<" longestMs="<<std::exchange(rt->longestLockNs,0ull)/1e6<<std::endl;
    if (compute.samples) rt->log<<"compute samples="<<compute.samples
        <<" GPU us/sample="<<compute.sampledGpuNs/compute.samples/1000
        <<" CPU fence us/sample="<<double(compute.sampledWaitNs)/compute.samples/1000<<std::endl;
    auto &mesh=rt->meshes;
    rt->log<<"mesh hits="<<std::exchange(mesh.hits,0ull)<<" residentKB="<<mesh.bytes/1024
           <<" residentUploadKB/frame="<<std::exchange(mesh.uploaded,0ull)*perFrame/1024
           <<" streamedKB/frame="<<std::exchange(mesh.streamed,0ull)*perFrame/1024
           <<" indexHits="<<std::exchange(mesh.indexHits,0ull)<<" scans="<<std::exchange(mesh.indexChecks,0ull)<<std::endl;
    const auto coreNs=rt->scripts.stats().coreNs;
    const auto previous=std::exchange(rt->lastCoreNs,coreNs);
    rt->log<<"compute CPU ms/frame submit="<<compute.submitNs*perFrame/1e6
           <<" fence="<<compute.waitNs*perFrame/1e6<<" imageFence="<<compute.imageWaitNs*perFrame/1e6
           <<" core="<<(coreNs-std::min(coreNs,previous))*perFrame/1e6
           <<" readback="<<compute.readbackNs*perFrame/1e6<<" readbackKB="<<compute.readbackBytes*perFrame/1024
           <<" interval GPU="<<compute.dispatches<<" images="<<compute.images<<" small="<<compute.small
           <<" repacked="<<compute.repacked<<" reusedDispatches="<<compute.replays<<"/"<<compute.comparisons
           <<" staticUploads="<<compute.staticUploads<<" staticHits="<<compute.staticHits
           <<" savedKB/frame="<<compute.staticBytesSaved*perFrame/1024
           <<" sparseUploads="<<compute.sparseUploads<<" sparseHits="<<compute.sparseHits
           <<" sparseSavedKB/frame="<<compute.sparseBytesSaved*perFrame/1024
           <<" inputKB/frame="<<compute.inputBytes*perFrame/1024<<" trimmedKB/frame="<<compute.trimmedBytes*perFrame/1024<<std::endl;
    std::vector<std::pair<uint64_t,std::string>> costs;
    for (auto &[name,c]:rt->costs) costs.emplace_back(c.ns,name);
    std::sort(costs.rbegin(),costs.rend());
    rt->log<<"snapshot hits="<<std::exchange(rt->cacheHits,0ull)<<" vertexAliases="<<std::exchange(rt->aliasBindings,0ull)
           <<" sharedConstants="<<std::exchange(rt->sharedConstants,0ull)<<" patched="<<rt->patched
           <<" patch failures="<<rt->patchFailed<<"; shader CPU ms/frame and interval calls:";
    for (size_t i=0;i<std::min<size_t>(costs.size(),6);++i) {
        auto &[ns,name]=costs[i];
        rt->log<<" "<<name<<" "<<double(ns)/1e6/std::max(1u,frames)<<"ms/"<<rt->costs[name].calls;
    }
    rt->costs.clear();
    rt->log<<std::endl;
    std::vector<std::pair<u32,std::string>> reasons;
    for(auto &[why,n]:rt->reasons) reasons.emplace_back(n,why);
    std::sort(reasons.rbegin(),reasons.rend());
    for(size_t i=0;i<std::min<size_t>(reasons.size(),10);++i)
        rt->log<<"fallback "<<reasons[i].first<<" x "<<reasons[i].second<<std::endl;
    rt->reasons.clear();
    if (rt->setsBuilt || rt->effectsBuilt)
        rt->log<<"graphics sets built="<<std::exchange(rt->setsBuilt,0ull)
            <<" reused="<<std::exchange(rt->setsReused,0ull)<<" FX built="<<std::exchange(rt->effectsBuilt,0ull)
            <<" reused="<<std::exchange(rt->effectsReused,0ull)<<'\n';
    if (rt->desc.spanningWrites || rt->desc.spanningCopies || rt->desc.spanningTemplates)
        rt->log<<"cross-binding updates writes="<<std::exchange(rt->desc.spanningWrites,0u)
            <<" copies="<<std::exchange(rt->desc.spanningCopies,0u)
            <<" templates="<<std::exchange(rt->desc.spanningTemplates,0u)<<'\n';
    if (rt->textureHashBytes || rt->gameImagesRead)
        rt->log<<"texture uploads KB="<<std::exchange(rt->textureHashBytes,0ull)/1024
               <<" hash ms="<<rt->textureHashCost.per(1)<<" restored views="<<std::exchange(rt->gameImagesRead,0ull)<<'\n';
    if (rt->desc.retainedUploads || rt->desc.retainedHits || rt->desc.staleUploads)
        rt->log<<"texture sources retainedKB="<<rt->desc.retainedBytes/1024
               <<" saved="<<std::exchange(rt->desc.retainedUploads,0ull)
               <<" hits="<<std::exchange(rt->desc.retainedHits,0ull)
               <<" stale="<<std::exchange(rt->desc.staleUploads,0ull)<<'\n';
    if (rt->checkedWindows || rt->unavailableWindows)
        rt->log<<"instance windows checked="<<std::exchange(rt->checkedWindows,0u)
            <<" changed="<<std::exchange(rt->changedWindows,0u)<<" unavailable="<<std::exchange(rt->unavailableWindows,0u)<<'\n';
    auto &clock=rt->clock;
    rt->log<<"frame submissions scripts="<<std::exchange(clock.batches,0u)
           <<" signalled="<<std::exchange(clock.signalled,0u)
           <<" beforeNextDraw="<<std::exchange(clock.handoffs,0u)
           <<" presentsDuringRecording="<<std::exchange(clock.duringRecording,0u)
           <<" earlierBatches="<<std::exchange(clock.late,0u)<<'\n';
    if (!rt->sampleStart) rt->sampleStart=rt->frame+1;
}

void release(Upload &u) {
    if (u.buffer) api.DestroyBuffer(rt->device, u.buffer, nullptr);
    if (u.memory) api.FreeMemory(rt->device, u.memory, nullptr);
    u = {};
}

bool upload(std::span<const unsigned char> source, Upload &out) {
    if (source.empty() || source.size()>256ull*1024*1024) return false;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=source.size();
    info.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkDevice d = rt->device;
    if (api.CreateBuffer(d, &info, nullptr, &out.buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements requirements;
    api.GetBufferMemoryRequirements(d, out.buffer, &requirements);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = requirements.size;
    constexpr auto properties = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (u32 i = 0; i < rt->memory.memoryTypeCount; ++i) {
        if (!(requirements.memoryTypeBits & (1u << i)) ||
            (rt->memory.memoryTypes[i].propertyFlags & properties) != properties) continue;
        alloc.memoryTypeIndex = i;
        if (api.AllocateMemory(d, &alloc, nullptr, &out.memory) != VK_SUCCESS) continue;
        if (api.BindBufferMemory(d, out.buffer, out.memory, 0) != VK_SUCCESS) break;
        void *dst{};
        if (api.MapMemory(d, out.memory, 0, info.size, 0, &dst) != VK_SUCCESS) break;
        memcpy(dst,source.data(),source.size());
        api.UnmapMemory(d, out.memory);
        out.bytes = info.size;
        return true;
    }
    release(out);
    return false;
}

u32 index_at(const unsigned char *bytes, size_t i, u32 width) {
    u32 n = 0;
    std::memcpy(&n, bytes + i * width, width);
    return n;
}

VkResult VKAPI_CALL onCreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *info,
        const VkAllocationCallbacks *allocator, VkDevice *device) {
    VkPhysicalDeviceProperties p;
    api.GetPhysicalDeviceProperties(gpu, &p);
    if (active.load() || p.vendorID != 0x10de || p.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        return api.CreateDevice(gpu,info,allocator,device);
    auto request=*info;
    ef::ComputeQueue queue;
    bool reserved=queue.reserve(gpu,request,api.GetPhysicalDeviceQueueFamilyProperties);
    auto result=api.CreateDevice(gpu,&request,allocator,device);
    if (result!=VK_SUCCESS && reserved) {
        queue.family=UINT32_MAX;
        result=api.CreateDevice(gpu,info,allocator,device);
    }
    if (result!=VK_SUCCESS) return result;
    std::unique_lock lock(rt->guard);
    if (rt->device) return result;
    rt->device = *device;
    rt->clock={};rt->transitions={};rt->frameTimes={};rt->frame=rt->lastFrame=1;
    rt->samples.clear();rt->sampleStart=0;
    rt->slash={};rt->traceMenu=0;
    rt->maxSets=p.limits.maxBoundDescriptorSets;
    VkDescriptorSetLayoutBinding extras[]={
        {0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {1,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT},
        {2,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT}
    };
    VkDescriptorSetLayoutCreateInfo fx{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    fx.bindingCount=3;fx.pBindings=extras;
    if (api.CreateDescriptorSetLayout(*device,&fx,nullptr,&rt->fxLayout)!=VK_SUCCESS) rt->fxLayout=nullptr;
    rt->transparent.data=std::make_shared<ef::Data>();
    rt->transparent.data->image=true;
    rt->transparent.data->width=rt->transparent.data->height=1;
    rt->opaque.data=std::make_shared<ef::Data>(*rt->transparent.data);
    rt->opaque.data->opaqueBlank=true;
    api.GetPhysicalDeviceMemoryProperties(gpu, &rt->memory);
    u32 familyCount=0;
    api.GetPhysicalDeviceQueueFamilyProperties(gpu,&familyCount,nullptr);
    rt->families.resize(familyCount);
    api.GetPhysicalDeviceQueueFamilyProperties(gpu,&familyCount,rt->families.data());
    queue.timestampPeriod=p.limits.timestampPeriod;
    try {
        rt->kernels.start(*device,rt->memory,queue,api.device,rt->log);
        rt->scripts.set_dispatch([](const fs::path &path,ef::Compute &cs){
            Timing::Measure measure{rt->gpuCost};
            const auto result=rt->kernels.execute(path,cs);
            auto u8=path.filename().u8string();
            auto &cost=rt->costs[std::string(u8.begin(),u8.end())];
            cost.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-measure.start).count();
            ++cost.calls;
            return result;
        });
        rt->scripts.load(rt->base / "Mods");
        rt->kernels.prewarm(rt->scripts.compute_files());
        rt->activity.configure(rt->scripts);
        const auto &stats=rt->scripts.stats();
        rt->log<<"scripts="<<stats.files<<" instructions="<<stats.actions<<" selectors="<<stats.selectors
               <<" callbacks="<<stats.callbacks<<" compute_family="<<queue.family<<std::endl;
        rt->log << p.deviceName << std::endl;
    } catch (...) {
        rt->log << "Rule loading failed. Leaving draws unchanged." << std::endl;
        rt->scripts=ef::Scripts{};
    }
    rt->started=rt->last = std::chrono::steady_clock::now();
    track_meshes.store(true);
    active.store(*device);
    return result;
}

void close_surface(Surface &surface);
void VKAPI_CALL onDestroyDevice(VkDevice d, const VkAllocationCallbacks *a) {
    if (d && d == active.load()) {
        std::unique_lock lock(rt->guard);
        active.store(nullptr);
        track_meshes.store(false);
        for (auto &[chain,surface]:rt->surfaces) close_surface(surface);
        rt->surfaces.clear();rt->queues.clear();rt->families.clear();
        rt->activity.close();
        if (!rt->scripts.persist(rt->base/"ef-vulkan-user.ini"))
            rt->log<<"Could not save pending settings on device shutdown"<<std::endl;
        rt->scripts=ef::Scripts{};
        while (!rt->recordings.empty()) reset_recording(rt->recordings.begin()->first,true);
        rt->kernels.stop();
        rt->uploads.clear();
        rt->meshes={};
        rt->buffers.clear();
        rt->mapped.clear();
        rt->commands.clear();
        rt->pools.clear();
        for(auto &[_,p]:rt->pipelines)
            for (auto extra:{p.wide,p.fx,p.wideFx}) if (extra) api.DestroyPipeline(d,extra,nullptr);
        for(auto &[_,shader]:rt->desc.fragments)
            for (auto &[_,module]:shader.variants) if (module) api.DestroyShaderModule(d,module,nullptr);
        rt->pipelines.clear();
        rt->layouts.clear();
        rt->desc={};
        rt->transparent={};rt->opaque={};
        if (rt->fxLayout) api.DestroyDescriptorSetLayout(d,rt->fxLayout,nullptr);
        rt->fxLayout=nullptr;
        rt->device = nullptr;
    }
    api.DestroyDevice(d, a);
}

VkResult VKAPI_CALL onCreateBuffer(VkDevice d, const VkBufferCreateInfo *i, const VkAllocationCallbacks *a, VkBuffer *b) {
    auto r = api.CreateBuffer(d, i, a, b);
    if (r == VK_SUCCESS && d == active.load() && (i->usage & (VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT))) {
        std::unique_lock lock(rt->guard);
        auto &buffer=rt->buffers[*b];
        buffer = {nullptr,0,i->size,(i->usage&VK_BUFFER_USAGE_INDEX_BUFFER_BIT)!=0,++rt->nextResource};
        buffer.gpuWritable=(i->usage&(VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT|
            VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT))!=0;
        buffer.transferDst=(i->usage&VK_BUFFER_USAGE_TRANSFER_DST_BIT)!=0;
    }
    return r;
}
void VKAPI_CALL onDestroyBuffer(VkDevice d, VkBuffer b, const VkAllocationCallbacks *a) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        rt->buffers.erase(b);
    }
    api.DestroyBuffer(d, b, a);
}
void bind(VkBuffer b, VkDeviceMemory memory, VkDeviceSize offset) {
    auto it = rt->buffers.find(b);
    if (it != rt->buffers.end()) {
        it->second.memory = memory;
        it->second.offset = offset;
    }
}
VkResult VKAPI_CALL onBindBufferMemory(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize offset) {
    auto r = api.BindBufferMemory(d, b, m, offset);
    if (r == VK_SUCCESS && d == active.load()) {
        std::unique_lock lock(rt->guard);
        bind(b, m, offset);
    }
    return r;
}
VkResult onBindBufferMemory2(PFN_vkBindBufferMemory2 next,VkDevice d, u32 count, const VkBindBufferMemoryInfo *infos) {
    auto r = next(d, count, infos);
    if (r == VK_SUCCESS && d == active.load()) {
        std::unique_lock lock(rt->guard);
        for (u32 i = 0; i < count; ++i) bind(infos[i].buffer, infos[i].memory, infos[i].memoryOffset);
    }
    return r;
}
void forget(VkDevice d, VkDeviceMemory m) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        rt->mapped.erase(m);
    }
}
void record_map(VkDevice d, VkDeviceMemory m, VkDeviceSize off, VkDeviceSize size, void *ptr) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        rt->mapped[m] = {static_cast<const unsigned char *>(ptr), off, size};
    }
}
VkResult VKAPI_CALL onMapMemory(VkDevice d, VkDeviceMemory m, VkDeviceSize off, VkDeviceSize size, VkMemoryMapFlags flags, void **out) {
    auto r = api.MapMemory(d, m, off, size, flags, out);
    if (r == VK_SUCCESS) record_map(d, m, off, size, *out);
    return r;
}
VkResult onMapMemory2(PFN_vkMapMemory2 next,VkDevice d, const VkMemoryMapInfo *i, void **out) {
    auto r = next(d, i, out);
    if (r == VK_SUCCESS) record_map(d, i->memory, i->offset, i->size, *out);
    return r;
}
void VKAPI_CALL onUnmapMemory(VkDevice d, VkDeviceMemory m) {
    forget(d, m);
    api.UnmapMemory(d, m);
}
VkResult onUnmapMemory2(PFN_vkUnmapMemory2 next,VkDevice d, const VkMemoryUnmapInfo *i) {
    auto r=next(d,i);
    if (r==VK_SUCCESS) forget(d,i->memory);
    return r;
}
void VKAPI_CALL onFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) {
    forget(d, m);
    api.FreeMemory(d, m, a);
}

#include "descriptors.inl"
#include "index_tracking.inl"
#include "texture_tracking.inl"
#include "render_targets.inl"
VkResult VKAPI_CALL onCreateGraphicsPipelines(VkDevice d, VkPipelineCache cache, u32 count,
        const VkGraphicsPipelineCreateInfo *info, const VkAllocationCallbacks *a, VkPipeline *out) {
    auto r = api.CreateGraphicsPipelines(d, cache, count, info, a, out);
    if (!track_meshes.load() || d != active.load() || r != VK_SUCCESS) return r;
    std::unique_lock lock(rt->guard);
    Timing::Measure setup{rt->graphicsSetup};
    for (u32 i = 0; i < count; ++i) {
        if (!out[i] || !info[i].pVertexInputState) continue;
        auto &input = *info[i].pVertexInputState;
        Layout layout{};
        const auto pass=rt->desc.passes.find(info[i].renderPass);
        if (pass!=rt->desc.passes.end() && info[i].subpass<pass->second.size())
            layout.targets=pass->second[info[i].subpass];
        if (const auto *depth=info[i].pDepthStencilState;depth && (!layout.targets.known || layout.targets.depth)) {
            layout.depthTest=depth->depthTestEnable;
            layout.depthWrite=depth->depthWriteEnable;
            layout.depthCompare=depth->depthCompareOp;
            layout.stencil=depth->stencilTestEnable;
        }
        auto li=rt->layouts.find(info[i].layout);
        if (li!=rt->layouts.end()) layout.layout=li->second;
        for (u32 stage=0;stage<info[i].stageCount;++stage) {
            auto &desc=info[i].pStages[stage];
            auto it=rt->desc.shaders.find(desc.module);
            if (it==rt->desc.shaders.end()) continue;
            if (desc.stage==VK_SHADER_STAGE_VERTEX_BIT) layout.vs=it->second;
            if (desc.stage==VK_SHADER_STAGE_FRAGMENT_BIT) layout.ps=it->second;
        }
        if (auto *dynamic = info[i].pDynamicState) {
            for (u32 k = 0; k < dynamic->dynamicStateCount; ++k) {
                auto s = dynamic->pDynamicStates[k];
                if (s==VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) layout.dynamicStride=true;
                if (s==VK_DYNAMIC_STATE_VERTEX_INPUT_EXT) layout.fixed=false;
                if (s==VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE) layout.dynamicDepth|=1u<<ef::SampledDepth::Test;
                if (s==VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE) layout.dynamicDepth|=1u<<ef::SampledDepth::Write;
                if (s==VK_DYNAMIC_STATE_DEPTH_COMPARE_OP) layout.dynamicDepth|=1u<<ef::SampledDepth::Compare;
                if (s==VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE) layout.dynamicDepth|=1u<<ef::SampledDepth::Stencil;
            }
        }
        for (u32 j = 0; j < input.vertexBindingDescriptionCount; ++j) {
            auto &b = input.pVertexBindingDescriptions[j];
            if (b.inputRate==VK_VERTEX_INPUT_RATE_INSTANCE) continue;
            if (b.binding>=layout.stride.size()) {layout.fixed=false;continue;}
            layout.perVertex[b.binding]=true;
            layout.stride[b.binding]=b.stride;
        }
        make_fx_pipeline(info[i],cache,layout,layout.fx);
        // Build the wider bone-index variant while the game still owns the
        // shader modules, render pass and the full pipeline create chain.
        if (layout.fixed && layout.perVertex[2] && input.vertexAttributeDescriptionCount) {
            auto attrs=std::vector(input.pVertexAttributeDescriptions,input.pVertexAttributeDescriptions+input.vertexAttributeDescriptionCount);
            bool change=false;
            for(auto &attr:attrs) if (attr.binding==2 && attr.format==VK_FORMAT_R8G8B8A8_UINT) {
                layout.blendOffset=attr.offset;
                attr.format=VK_FORMAT_R16G16B16A16_UINT;
                change=true;
            }
            if (change && !(info[i].flags&VK_PIPELINE_CREATE_DERIVATIVE_BIT)) {
                auto bindings=std::vector(input.pVertexBindingDescriptions,input.pVertexBindingDescriptions+input.vertexBindingDescriptionCount);
                for (auto &b:bindings) if (b.binding==2) b.stride=layout.stride[2]==4?8:16;
                auto vertex=input;
                vertex.pVertexBindingDescriptions=bindings.data();
                vertex.pVertexAttributeDescriptions=attrs.data();
                auto variant=info[i];
                variant.pVertexInputState=&vertex;
                api.CreateGraphicsPipelines(d,cache,1,&variant,nullptr,&layout.wide);
                if (layout.wide) make_fx_pipeline(variant,cache,layout,layout.wideFx);
            }
        }
        rt->pipelines[out[i]] = std::move(layout);
    }
    return r;
}
void VKAPI_CALL onDestroyPipeline(VkDevice d, VkPipeline p, const VkAllocationCallbacks *a) {
    if (track_meshes.load() && d == active.load()) {
        std::unique_lock lock(rt->guard);
        auto it=rt->pipelines.find(p);
        if (it!=rt->pipelines.end()) {
            for (auto extra:{it->second.wide,it->second.fx,it->second.wideFx})
                if (extra) api.DestroyPipeline(d,extra,nullptr);
            rt->pipelines.erase(it);
        }
    }
    api.DestroyPipeline(d, p, a);
}

VkResult VKAPI_CALL onAllocateCommandBuffers(VkDevice d, const VkCommandBufferAllocateInfo *i, VkCommandBuffer *commands) {
    auto r = api.AllocateCommandBuffers(d, i, commands);
    if (r == VK_SUCCESS && d == active.load()) {
        std::unique_lock lock(rt->guard);
        for (u32 n = 0; n < i->commandBufferCount; ++n) rt->pools[commands[n]] = i->commandPool;
    }
    return r;
}
void VKAPI_CALL onFreeCommandBuffers(VkDevice d, VkCommandPool pool, u32 count, const VkCommandBuffer *commands) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        for (u32 n = 0; n < count; ++n) {
            reset_recording(commands[n],true);
            rt->commands.erase(commands[n]);
            rt->pools.erase(commands[n]);
        }
    }
    api.FreeCommandBuffers(d, pool, count, commands);
}
void VKAPI_CALL onDestroyCommandPool(VkDevice d, VkCommandPool pool, const VkAllocationCallbacks *a) {
    if (d == active.load()) {
        std::unique_lock lock(rt->guard);
        std::erase_if(rt->pools, [pool](const auto &entry) {
            if (entry.second != pool) return false;
            reset_recording(entry.first,true);
            rt->commands.erase(entry.first);
            return true;
        });
    }
    api.DestroyCommandPool(d, pool, a);
}
VkResult VKAPI_CALL onResetCommandPool(VkDevice d,VkCommandPool pool,VkCommandPoolResetFlags flags) {
    auto r=api.ResetCommandPool(d,pool,flags);
    if (d==active.load() && r==VK_SUCCESS) {
        std::unique_lock lock(rt->guard);
        for (auto &[cmd,bound]:rt->pools) if (bound==pool) {
            reset_recording(cmd,(flags&VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT)!=0);
            rt->commands.erase(cmd);
        }
    }
    return r;
}
VkResult VKAPI_CALL onBeginCommandBuffer(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *i) {
    auto r = api.BeginCommandBuffer(cmd, i);
    if (r == VK_SUCCESS && active.load()) {
        std::unique_lock lock(rt->guard);
        reset_recording(cmd,false);
        rt->commands[cmd] = {};
        if ((i->flags&VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT) && i->pInheritanceInfo)
            bind_framebuffer(rt->commands[cmd],i->pInheritanceInfo->framebuffer,nullptr);
    }
    return r;
}
void VKAPI_CALL onCmdBindPipeline(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipeline p) {
    if (point == VK_PIPELINE_BIND_POINT_GRAPHICS && track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        rt->commands[cmd].pipeline = p;
    }
    api.CmdBindPipeline(cmd, point, p);
}
void VKAPI_CALL onCmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkIndexType type) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &s = rt->commands[cmd];
        s.ib = {b, off};
        s.type = type;
        s.indexSize=0;
    }
    api.CmdBindIndexBuffer(cmd, b, off, type);
}
void onCmdBindIndexBuffer2(PFN_vkCmdBindIndexBuffer2 next,VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkDeviceSize size, VkIndexType type) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &s=rt->commands[cmd];
        s.ib={b,off}; s.type=type; s.indexSize=size;
        s.bindIndex2=next;
    }
    next(cmd, b, off, size, type);
}
void VKAPI_CALL onCmdBindVertexBuffers(VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b, const VkDeviceSize *o) {
    if (track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        auto &s = rt->commands[cmd];
        for (u32 i = 0; i < n && i + first < s.vb.size(); ++i) {
            s.vb[first+i] = {b[i], o[i]};s.sized[first+i]=false;
        }
    }
    api.CmdBindVertexBuffers(cmd, first, n, b, o);
}
void onCmdBindVertexBuffers2(PFN_vkCmdBindVertexBuffers2 next,VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b,
        const VkDeviceSize *off, const VkDeviceSize *sizes, const VkDeviceSize *strides) {
    if (track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        auto &s=rt->commands[cmd];
        for (u32 i=0;i<n && first+i<s.vb.size();++i) {
            s.vb[first+i]={b[i],off[i]};
            s.sized[first+i]=sizes!=nullptr;
            if (sizes) s.sizes[first+i]=sizes[i];
            if (strides) {s.strides[first+i]=strides[i];s.dynamicStride[first+i]=true;}
        }
        s.bindVertices2=next;
        s.dynamicBindings=std::any_of(s.sized.begin(),s.sized.end(),[](bool v){return v;});
    }
    next(cmd, first, n, b, off, sizes, strides);
}

u32 region_crc(Region &region,VkDeviceSize offset,std::span<const unsigned char> bytes) {
    if (bytes.empty()) return 0;
    Timing::Measure timing{rt->hashCost};
    if (region.regions.size()>4096) region.regions.clear();
    auto &memo=region.regions[{offset,bytes.size()}];
    if (memo.checked==rt->frame) return memo.hash;
    memo.checked=rt->frame;
    const auto sample=ef::region_sample(bytes.data(),bytes.size());
    if (!memo.last || memo.samples!=sample || rt->frame-memo.last>=120) {
        memo.samples=sample;
        memo.hash=ef::mapped_crc(bytes.data(),bytes.size());
        memo.last=rt->frame;
        rt->hashBytes+=bytes.size();
    }
    return memo.hash;
}
#include "scriptdraw.inl"
static void sample_menu_key(uint64_t now);
void end_frame(char boundary);
bool replace(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    std::unique_lock lock(rt->guard,std::try_to_lock);
    if (!lock) {
        const auto waiting=std::chrono::steady_clock::now();
        lock.lock();
        const auto ns=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-waiting).count());
        ++rt->lockStalls;
        rt->lockWait.ns+=ns;
        rt->longestLockNs=std::max(rt->longestLockNs,ns);
    }
    sample_menu_key(GetTickCount64());
    rt->clock.drew=true;
    auto found = rt->commands.find(cmd);
    if (found == rt->commands.end()) return false;
    ++found->second.indexed;
    if (!rt->scripts.wants_draw(count,first,base)) return false;
    auto &s = found->second;
    const u32 width = s.type == VK_INDEX_TYPE_UINT16 ? 2 : s.type == VK_INDEX_TYPE_UINT32 ? 4 : 0;
    auto ib = rt->buffers.find(s.ib.buffer);
    if (!width || ib == rt->buffers.end()) return false;
    const auto offset=s.ib.offset+uint64_t(first)*width, bytes=uint64_t(count)*width;
    if (s.indexSize && (uint64_t(first)+count)*width>s.indexSize) return false;
    const auto local=local_indices(s);
    const auto data=local?local->read(offset,bytes):mapped_bytes({s.ib.buffer,offset},bytes);
    if (data.size()!=bytes) { ++rt->unmapped;return false; }
    ++rt->tested;
    // Unsubmitted contents must never populate the shared per-frame memo.
    const auto hash=local?ef::crc32c(data.data(),data.size()):region_crc(ib->second,offset,data);
    if (rt->scripts.interested(hash,count,first,base)) {
        if (rt->clock.before_script(GetTickCount64())) end_frame('D');
        s.lastScript=rt->clock.lastScript;
        try { return scripted_draw(cmd,s,hash,count,instances,first,base,start); }
        catch (...) { ++rt->fallback;return false; }
    }
    return false;
}
void VKAPI_CALL onCmdDrawIndexed(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    ++rt->draws;
    if (!count || !instances || !active.load() || !replace(cmd, count, instances, first, base, start))
        api.CmdDrawIndexed(cmd, count, instances, first, base, start);
}
#include "frame.inl"
#include "present.inl"
void end_frame(char boundary) {
    rt->frameTimes.note(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    if (rt->sampleStart && rt->frame==rt->sampleStart+1) {
        for (const auto &[key,n]:rt->samples)
            rt->log<<"passes "<<rt->sampleStart<<" "<<n[0]<<"/"<<n[1]<<" "<<key<<'\n';
        rt->samples.clear();
        rt->sampleStart=0;
        rt->log.flush();
    }
    const bool capture=rt->transitions.finish(rt->frame,boundary,[](const auto &s) {
        rt->log<<"transition frame="<<s.frame<<" by="<<s.boundary<<" focus="<<s.focus
               <<" focusChanged="<<s.focusChange<<" multi="<<s.multi<<" rateChanged="<<s.rateChange
               <<" presents="<<s.presents<<" during="<<s.during<<" batches="<<s.batches
               <<" signalled="<<s.signals<<" paired="<<s.paired<<" unmatched="<<s.unpaired
               <<" mismatches="<<s.mismatches<<" example="<<std::hex<<s.example<<std::dec<<'\n';
    });
    ++rt->frame;
    if (capture && !rt->sampleStart) rt->sampleStart=rt->frame;
    rt->meshes.expire(rt->frame);
    Timing::Measure timer{rt->uiCost};
    try { present_scripts(); } catch (...) { rt->log<<"Frame scripts failed"<<std::endl; }
}
void onSetLatencyMarkerNV(PFN_vkSetLatencyMarkerNV next,VkDevice device,VkSwapchainKHR swapchain,const VkSetLatencyMarkerInfoNV *info) {
    next(device,swapchain,info);
    if (device==active.load() && info && info->marker==VK_LATENCY_MARKER_PRESENT_START_NV) {
        std::unique_lock lock(rt->guard);
        if (rt->clock.marker(info->presentID,GetTickCount64())) end_frame('R');
    }
}
void onCmdExecuteCommands(PFN_vkCmdExecuteCommands next,VkCommandBuffer cmd,u32 count,const VkCommandBuffer *children) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &parent=rt->commands[cmd];
        for (u32 i=0;i<count;++i) {
            auto found=rt->commands.find(children[i]);
            if (found==rt->commands.end() || children[i]==cmd) continue;
            parent.indexed+=found->second.indexed;
            parent.lastScript=std::max(parent.lastScript,found->second.lastScript);
            if (const auto &child=found->second.indices) {
                auto &writes=index_commands(parent).writes;
                writes.insert(writes.end(),child->writes.begin(),child->writes.end());
            }
            const auto &checks=found->second.instances;
            if (!checks.empty() && parent.instances.size()<512)
                parent.instances.insert(parent.instances.end(),checks.begin(),checks.end());
        }
    }
    next(cmd,count,children);
}
template<class Submit> void note_submission(VkQueue queue,u32 n,const Submit *submits,std::optional<IndexBatch> &batch) {
    if (!active.load()) return;
    std::unique_lock lock(rt->guard);
    u32 draws=0;
    uint64_t lastScript=0;
    bool signals=false;
    for (u32 i=0;i<n;++i) {
        const auto &s=submits[i];
        if constexpr (std::is_same_v<Submit,VkSubmitInfo>) signals|=s.signalSemaphoreCount!=0;
        else signals|=s.signalSemaphoreInfoCount!=0;
        auto note=[&](VkCommandBuffer cmd) {
            auto it=rt->commands.find(cmd);
            if (it==rt->commands.end()) return;
            if (auto &indices=it->second.indices) {
                if (!batch) batch.emplace();
                for (auto &write:indices->writes) apply_index_write(*batch,write);
                indices->local.clear();
                indices->applied=0;
            }
            draws+=it->second.indexed;
            lastScript=std::max(lastScript,it->second.lastScript);
            for (const auto &check:it->second.instances) {
                const auto bytes=check.window.read();
                if (bytes.empty()) {++rt->unavailableWindows;continue;}
                ++rt->checkedWindows;
                if (ef::mapped_crc(bytes.data(),bytes.size())!=check.digest && ++rt->changedWindows<=8)
                    rt->log<<"instance changed before submit ib="<<std::hex<<check.hash<<std::dec<<" frame="<<rt->frame<<'\n';
            }
            it->second.instances.clear();
        };
        if constexpr (std::is_same_v<Submit,VkSubmitInfo>) {
            for (u32 j=0;j<s.commandBufferCount;++j) note(s.pCommandBuffers[j]);
        } else {
            for (u32 j=0;j<s.commandBufferInfoCount;++j) note(s.pCommandBufferInfos[j].commandBuffer);
        }
    }
    const auto now=GetTickCount64();
    sample_menu_key(now);
    if (lastScript) rt->transitions.submit(signals);
    rt->clock.submission(GetCurrentThreadId(),draws,now,lastScript!=0,signals,reinterpret_cast<uintptr_t>(queue),lastScript);
}
VkResult VKAPI_CALL onQueueSubmit(VkQueue q,u32 n,const VkSubmitInfo *submits,VkFence fence) {
    std::optional<IndexBatch> batch;
    note_submission(q,n,submits,batch);
    return publish_indices(batch,api.QueueSubmit(q,n,submits,fence));
}
VkResult onQueueSubmit2(PFN_vkQueueSubmit2 next,VkQueue q,u32 n,const VkSubmitInfo2 *submits,VkFence fence) {
    std::optional<IndexBatch> batch;
    note_submission(q,n,submits,batch);
    return publish_indices(batch,next(q,n,submits,fence));
}
VkResult VKAPI_CALL onQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info) {
    ++rt->presents;
    VkPresentInfoKHR display=*info;
    VkSemaphore done{};
    {
        std::unique_lock lock(rt->guard);
        if (active.load()) sample_menu_key(GetTickCount64());
        if (active.load()) {
            rt->transitions.present(rt->clock.recording);
            if (rt->clock.present(GetTickCount64())) end_frame('P');
        }
        if (active.load() && info->swapchainCount==1) {
            try { done=paint(queue,*info); } catch (...) { rt->log<<"Menu rendering failed"<<std::endl; }
            if (done) {
                display.waitSemaphoreCount=1;
                display.pWaitSemaphores=&done;
                ++rt->painted;
                if (!rt->paintedOnce) {
                    rt->paintedOnce=true;
                    rt->log<<"Menu submitted"<<std::endl;
                }
            }
        }
        log_frame();
    }
    return api.QueuePresentKHR(queue, &display);
}
}

namespace {
// Promoted commands can have distinct core and extension entry points.
// Keep the original function for each name and lookup route: forwarding
// through the core export can fail on a device using only the extension.
template<class Fn,auto handler,bool deviceLookup,bool extension> struct Route;
template<typename R,typename... Args,auto handler,bool deviceLookup,bool extension>
struct Route<R (VKAPI_PTR *)(Args...),handler,deviceLookup,extension> {
    using Fn=R (VKAPI_PTR *)(Args...);
    static inline std::atomic<Fn> next{};
    static R VKAPI_CALL call(Args... args) {return handler(next.load(),args...);}
    static PFN_vkVoidFunction bind(PFN_vkVoidFunction real) {
        next.store(reinterpret_cast<Fn>(real));
        return reinterpret_cast<PFN_vkVoidFunction>(call);
    }
};

template<bool deviceLookup>
PFN_vkVoidFunction intercept(const char *name, PFN_vkVoidFunction real) {
    if (!real) return nullptr;
#define ROUTE(fn,suffix,alias) if (!std::strcmp(name,"vk" #fn suffix)) return Route<PFN_vk##fn,on##fn,deviceLookup,alias>::bind(real);
#define PROMOTED(fn,suffix) ROUTE(fn,"",false) ROUTE(fn,#suffix,true)
    PROMOTED(BindBufferMemory2,KHR)
    PROMOTED(MapMemory2,KHR)
    PROMOTED(UnmapMemory2,KHR)
    PROMOTED(CreateDescriptorUpdateTemplate,KHR)
    PROMOTED(UpdateDescriptorSetWithTemplate,KHR)
    PROMOTED(DestroyDescriptorUpdateTemplate,KHR)
    PROMOTED(CmdBindDescriptorSets2,KHR)
    PROMOTED(CmdBindIndexBuffer2,KHR)
    PROMOTED(CmdBindVertexBuffers2,EXT)
    PROMOTED(CreateRenderPass2,KHR)
    PROMOTED(CmdBeginRenderPass2,KHR)
    PROMOTED(CmdBeginRendering,KHR)
    PROMOTED(CmdSetDepthTestEnable,EXT)
    PROMOTED(CmdSetDepthWriteEnable,EXT)
    PROMOTED(CmdSetDepthCompareOp,EXT)
    PROMOTED(CmdSetStencilTestEnable,EXT)
    PROMOTED(CmdCopyBufferToImage2,KHR)
    PROMOTED(CmdCopyImage2,KHR)
    PROMOTED(CmdBlitImage2,KHR)
    PROMOTED(CmdResolveImage2,KHR)
    ROUTE(CmdClearColorImage,"",false)
    ROUTE(CmdCopyImage,"",false)
    ROUTE(CmdBlitImage,"",false)
    ROUTE(CmdResolveImage,"",false)
    PROMOTED(CmdCopyBuffer2,KHR)
    ROUTE(CmdUpdateBuffer,"",false)
    ROUTE(CmdFillBuffer,"",false)
    PROMOTED(QueueSubmit2,KHR)
    ROUTE(CmdExecuteCommands,"",false)
    ROUTE(SetLatencyMarkerNV,"",false)
#undef PROMOTED
#undef ROUTE
#define ENTRY(fn) if (api.fn && !std::strcmp(name, "vk" #fn)) return reinterpret_cast<PFN_vkVoidFunction>(&on##fn);
    ENTRY(CreateDevice)
    ENTRY(CreateRenderPass)
    ENTRY(DestroyRenderPass)
    ENTRY(CreateFramebuffer)
    ENTRY(DestroyFramebuffer)
    ENTRY(CmdBeginRenderPass)
    ENTRY(DestroyDevice)
    ENTRY(CreateBuffer)
    ENTRY(DestroyBuffer)
    ENTRY(BindBufferMemory)
    ENTRY(MapMemory)
    ENTRY(UnmapMemory)
    ENTRY(FreeMemory)
    ENTRY(BeginCommandBuffer)
    ENTRY(AllocateCommandBuffers)
    ENTRY(FreeCommandBuffers)
    ENTRY(DestroyCommandPool)
    ENTRY(ResetCommandPool)
    ENTRY(CreateGraphicsPipelines)
    ENTRY(CreateShaderModule)
    ENTRY(CreateImage)
    ENTRY(CreateImageView)
    ENTRY(DestroyImage)
    ENTRY(DestroyImageView)
    ENTRY(CmdCopyBufferToImage)
    ENTRY(CmdCopyBuffer)
    ENTRY(DestroyShaderModule)
    ENTRY(CreatePipelineLayout)
    ENTRY(DestroyPipelineLayout)
    ENTRY(CreateDescriptorSetLayout)
    ENTRY(DestroyDescriptorSetLayout)
    ENTRY(AllocateDescriptorSets)
    ENTRY(FreeDescriptorSets)
    ENTRY(UpdateDescriptorSets)
    ENTRY(CmdBindDescriptorSets)
    ENTRY(ResetDescriptorPool)
    ENTRY(DestroyDescriptorPool)
    ENTRY(DestroyPipeline)
    ENTRY(CmdBindPipeline)
    ENTRY(CmdBindIndexBuffer)
    ENTRY(CmdBindVertexBuffers)
    ENTRY(CmdDrawIndexed)
    ENTRY(QueuePresentKHR)
    ENTRY(QueueSubmit)
    ENTRY(CreateSwapchainKHR)
    ENTRY(DestroySwapchainKHR)
    ENTRY(GetDeviceQueue)
    ENTRY(GetDeviceQueue2)
#undef ENTRY
    return real;
}

PFN_vkVoidFunction VKAPI_CALL device_proc(VkDevice d, const char *name) {
    auto real = api.device(d, name);
    return d && d == active.load() ? intercept<true>(name, real) : real;
}
PFN_vkVoidFunction VKAPI_CALL instance_proc(VkInstance i, const char *name) {
    auto real = api.instance(i, name);
    if (real && !std::strcmp(name, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(device_proc);
    return intercept<false>(name, real);
}
}

bool start_runtime(HMODULE loader, const fs::path &base) {
    if (!loader) return false;
    rt = new Runtime();
    rt->base = base;
    rt->log.open(base / "ef-vulkan.log", std::ios::trunc);
#define GET(fn) api.fn = reinterpret_cast<PFN_vk##fn>(GetProcAddress(loader, "vk" #fn));
    BASE_API(GET)
#undef GET
    if (!api.CreateDevice || !api.GetPhysicalDeviceProperties || !api.GetPhysicalDeviceMemoryProperties ||
        !api.CreateBuffer || !api.GetBufferMemoryRequirements || !api.AllocateMemory || !api.FreeMemory ||
        !api.MapMemory || !api.UnmapMemory || !api.BindBufferMemory || !api.DestroyBuffer ||
        !api.CmdBindIndexBuffer || !api.CmdBindVertexBuffers || !api.CmdDrawIndexed) return false;
    if (MH_Initialize() != MH_OK) return false;
    const auto ia = reinterpret_cast<void *>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
    const auto da = reinterpret_cast<void *>(GetProcAddress(loader, "vkGetDeviceProcAddr"));
    if (MH_CreateHook(ia, reinterpret_cast<void *>(instance_proc), reinterpret_cast<void **>(&api.instance)) != MH_OK ||
        MH_CreateHook(da, reinterpret_cast<void *>(device_proc), reinterpret_cast<void **>(&api.device)) != MH_OK ||
        MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        MH_Uninitialize();
        rt->log << "Vulkan loader unavailable" << std::endl;
        return false;
    }
    rt->log << "EF-Vulkan-Libs ready " << EF_BUILD << std::endl;
    return true;
}
