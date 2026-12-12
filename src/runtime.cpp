// Vulkan-only implementation. Only the Vulkan loader's public procedure
// lookups are decorated. All device calls dispatch through the loader.
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <MinHook.h>
#include "rules.h"
#include "shader.h"
#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <shared_mutex>

namespace {
using ef::u32;
namespace fs = std::filesystem;
#define BASE_API(X) X(CreateDevice) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(CreateBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(BindBufferMemory) X(MapMemory) \
    X(UnmapMemory) X(FreeMemory) X(DestroyBuffer) X(DestroyDevice) X(BeginCommandBuffer) X(FreeCommandBuffers) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdDrawIndexed) X(QueuePresentKHR) \
    X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdBindPipeline) X(BindBufferMemory2) \
    X(CmdBindVertexBuffers2) X(CmdBindIndexBuffer2) X(MapMemory2) X(UnmapMemory2)
struct Loader {
    PFN_vkGetInstanceProcAddr instance;
    PFN_vkGetDeviceProcAddr device;
#define FIELD(fn) PFN_vk##fn fn;
    BASE_API(FIELD)
#undef FIELD
} api{};

struct Region { VkDeviceMemory memory; VkDeviceSize offset, size; };
struct Mapping { const unsigned char *data; VkDeviceSize offset, size; };
struct Bound { VkBuffer buffer; VkDeviceSize offset; };
struct State {
    VkPipeline pipeline{};
    Bound ib{};
    VkIndexType type{};
    std::array<Bound, 16> vb{};
    bool dynamicBindings{};
};
struct Layout {
    std::array<u32, 16> stride{};
    bool fixed = true;
};
struct Upload {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    size_t bytes{};
};
struct Mesh {
    Bound ib{};
    VkIndexType type{};
    std::array<VkBuffer, 16> vb{};
    std::array<u32, 16> stride{};
    ef::Draw draw{};
    u32 minIndex = UINT32_MAX, maxIndex{};
};

struct Runtime {
    std::shared_mutex guard;
    VkDevice device{};
    VkPhysicalDeviceMemoryProperties memory{};
    ef::Program rules;
    ef::Scripts scripts;
    ef::Kernels kernels;
    std::map<fs::path, Upload> uploads;
    std::unordered_map<const ef::Rule *, Mesh> meshes;
    std::unordered_map<VkBuffer, Region> buffers;
    std::unordered_map<VkDeviceMemory, Mapping> mapped;
    std::unordered_map<VkCommandBuffer, State> commands;
    std::unordered_map<VkCommandBuffer, VkCommandPool> pools;
    std::unordered_map<VkPipeline, Layout> pipelines;
    std::atomic_uint64_t draws{}, tested{}, skipped{}, replaced{}, unavailable{}, presents{};
    std::atomic_uint64_t candidates{}, callbacks{}, unmapped{};
    fs::path base;
    std::ofstream log;
    std::chrono::steady_clock::time_point last;
    std::chrono::steady_clock::time_point started;
    bool drew{}, reloadKey{};
};
Runtime *rt;
std::atomic<VkDevice> active{};
std::atomic_bool track_meshes{};

void log_frame() {
    using namespace std::chrono;
    const auto now = steady_clock::now();
    if (now - rt->last < seconds(10)) return;
    rt->last = now;
    rt->log << "presents=" << rt->presents.exchange(0) << " indexed=" << rt->draws.exchange(0)
        << " hashed=" << rt->tested.exchange(0) << " skipped=" << rt->skipped.exchange(0)
        << " replaced=" << rt->replaced.exchange(0) << " unavailable=" << rt->unavailable.exchange(0)
        << " unmapped=" << rt->unmapped.exchange(0) << " pending_draws=" << rt->candidates.exchange(0)
        << " callback_draws=" << rt->callbacks.exchange(0) << std::endl;
}

void release(Upload &u) {
    if (u.buffer) api.DestroyBuffer(rt->device, u.buffer, nullptr);
    if (u.memory) api.FreeMemory(rt->device, u.memory, nullptr);
    u = {};
}

bool upload(const fs::path &file, Upload &out) {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    const std::streamoff length = stream.tellg();
    if (length <= 0 || length > 256ll * 1024 * 1024) return false;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = static_cast<size_t>(length);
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
        stream.seekg(0);
        stream.read(static_cast<char *>(dst), length);
        api.UnmapMemory(d, out.memory);
        if (!stream) break;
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

bool prepare(const ef::Rule &rule, Mesh &m) {
    m.draw = *rule.replacement;
    for (const auto &b : rule.bindings) {
        auto [entry, inserted] = rt->uploads.try_emplace(b.file);
        auto &u = entry->second;
        if ((inserted && !upload(b.file, u)) || !u.buffer || u.bytes % b.stride) return false;
        if (b.slot != ef::Binding::index) {
            m.vb[b.slot] = u.buffer;
            m.stride[b.slot] = b.stride;
            continue;
        }
        if (uint64_t(m.draw.first) + m.draw.count > u.bytes / b.stride) return false;
        m.ib = {u.buffer, 0};
        m.type = b.stride == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
        void *data{};
        if (api.MapMemory(rt->device, u.memory, 0, u.bytes, 0, &data) != VK_SUCCESS) return false;
        for (size_t i = 0; i < m.draw.count; ++i) {
            auto idx = index_at(static_cast<unsigned char *>(data), m.draw.first + i, b.stride);
            m.maxIndex = std::max(m.maxIndex, idx);
            m.minIndex = std::min(m.minIndex, idx);
        }
        api.UnmapMemory(rt->device, u.memory);
    }
    if (int64_t(m.minIndex) + m.draw.base < 0) return false;
    for (auto &b : rule.bindings) if (b.slot != ef::Binding::index &&
        int64_t(m.maxIndex) + m.draw.base >= int64_t(rt->uploads.at(b.file).bytes / b.stride)) return false;
    return m.ib.buffer != nullptr;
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
    api.GetPhysicalDeviceMemoryProperties(gpu, &rt->memory);
    try {
        rt->kernels.start(*device,rt->memory,queue,api.device,rt->log);
        rt->scripts.set_dispatch([](const fs::path &path,ef::Compute &cs){return rt->kernels.execute(path,cs);});
        rt->scripts.load(rt->base / "Mods");
        const auto &stats=rt->scripts.stats();
        rt->log<<"scripts="<<stats.files<<" instructions="<<stats.actions<<" selectors="<<stats.selectors
               <<" callbacks="<<stats.callbacks<<" compute_family="<<queue.family<<std::endl;
        rt->rules = ef::load(rt->base / "Mods");
        for (auto &[hash, rules] : rt->rules.by_hash) for (auto &rule : rules) if (rule.replacement) {
            Mesh m;
            if (prepare(rule, m)) rt->meshes.emplace(&rule, m);
        }
        rt->log << p.deviceName << " hashes=" << rt->rules.by_hash.size() << " meshes=" << rt->meshes.size()
            << " unsupported=" << rt->rules.ignored << " pending_hashes=" << rt->rules.pending.size() << std::endl;
    } catch (...) {
        rt->log << "Rule loading failed. Leaving draws unchanged." << std::endl;
        rt->rules = {};
    }
    rt->started=rt->last = std::chrono::steady_clock::now();
    track_meshes.store(!rt->meshes.empty() || rt->scripts.stats().selectors);
    active.store(*device);
    return result;
}

void VKAPI_CALL onDestroyDevice(VkDevice d, const VkAllocationCallbacks *a) {
    if (d && d == active.load()) {
        std::unique_lock lock(rt->guard);
        active.store(nullptr);
        track_meshes.store(false);
        rt->scripts=ef::Scripts{};
        rt->kernels.stop();
        for (auto &[file, u] : rt->uploads) release(u);
        rt->uploads.clear();
        rt->buffers.clear();
        rt->mapped.clear();
        rt->commands.clear();
        rt->pools.clear();
        rt->pipelines.clear();
        rt->meshes.clear();
        rt->rules = {};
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
        rt->buffers[*b] = {nullptr, 0, i->size};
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
VkResult VKAPI_CALL onBindBufferMemory2(VkDevice d, u32 count, const VkBindBufferMemoryInfo *infos) {
    auto r = api.BindBufferMemory2(d, count, infos);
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
VkResult VKAPI_CALL onMapMemory2(VkDevice d, const VkMemoryMapInfo *i, void **out) {
    auto r = api.MapMemory2(d, i, out);
    if (r == VK_SUCCESS) record_map(d, i->memory, i->offset, i->size, *out);
    return r;
}
void VKAPI_CALL onUnmapMemory(VkDevice d, VkDeviceMemory m) {
    forget(d, m);
    api.UnmapMemory(d, m);
}
VkResult VKAPI_CALL onUnmapMemory2(VkDevice d, const VkMemoryUnmapInfo *i) {
    forget(d, i->memory);
    return api.UnmapMemory2(d, i);
}
void VKAPI_CALL onFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) {
    forget(d, m);
    api.FreeMemory(d, m, a);
}

VkResult VKAPI_CALL onCreateGraphicsPipelines(VkDevice d, VkPipelineCache cache, u32 count,
        const VkGraphicsPipelineCreateInfo *info, const VkAllocationCallbacks *a, VkPipeline *out) {
    auto r = api.CreateGraphicsPipelines(d, cache, count, info, a, out);
    if (!track_meshes.load() || d != active.load() || r != VK_SUCCESS) return r;
    std::unique_lock lock(rt->guard);
    for (u32 i = 0; i < count; ++i) {
        if (!out[i] || !info[i].pVertexInputState) continue;
        auto &input = *info[i].pVertexInputState;
        Layout layout{};
        if (auto *dynamic = info[i].pDynamicState) {
            for (u32 k = 0; k < dynamic->dynamicStateCount; ++k) {
                auto s = dynamic->pDynamicStates[k];
                if (s == VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE || s == VK_DYNAMIC_STATE_VERTEX_INPUT_EXT) layout.fixed = false;
            }
        }
        for (u32 j = 0; j < input.vertexBindingDescriptionCount; ++j) {
            auto &b = input.pVertexBindingDescriptions[j];
            if (b.binding >= layout.stride.size() || b.inputRate != VK_VERTEX_INPUT_RATE_VERTEX || !b.stride) layout.fixed = false;
            else layout.stride[b.binding] = b.stride;
        }
        rt->pipelines[out[i]] = layout;
    }
    return r;
}
void VKAPI_CALL onDestroyPipeline(VkDevice d, VkPipeline p, const VkAllocationCallbacks *a) {
    if (track_meshes.load() && d == active.load()) {
        std::unique_lock lock(rt->guard);
        rt->pipelines.erase(p);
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
            rt->commands.erase(entry.first);
            return true;
        });
    }
    api.DestroyCommandPool(d, pool, a);
}
VkResult VKAPI_CALL onBeginCommandBuffer(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *i) {
    auto r = api.BeginCommandBuffer(cmd, i);
    if (r == VK_SUCCESS && active.load()) {
        std::unique_lock lock(rt->guard);
        rt->commands[cmd] = {};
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
    }
    api.CmdBindIndexBuffer(cmd, b, off, type);
}
void VKAPI_CALL onCmdBindIndexBuffer2(VkCommandBuffer cmd, VkBuffer b, VkDeviceSize off, VkDeviceSize size, VkIndexType type) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        rt->commands[cmd].ib = {}; // preserve explicit subranges
    }
    api.CmdBindIndexBuffer2(cmd, b, off, size, type);
}
void VKAPI_CALL onCmdBindVertexBuffers(VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b, const VkDeviceSize *o) {
    if (track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        auto &s = rt->commands[cmd];
        for (u32 i = 0; i < n && i + first < s.vb.size(); ++i) s.vb[first+i] = {b[i], o[i]};
    }
    api.CmdBindVertexBuffers(cmd, first, n, b, o);
}
void VKAPI_CALL onCmdBindVertexBuffers2(VkCommandBuffer cmd, u32 first, u32 n, const VkBuffer *b,
        const VkDeviceSize *off, const VkDeviceSize *sizes, const VkDeviceSize *strides) {
    if (track_meshes.load()) {
        std::unique_lock lock(rt->guard);
        rt->commands[cmd].dynamicBindings = true;
    }
    api.CmdBindVertexBuffers2(cmd, first, n, b, off, sizes, strides);
}

bool replace(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, u32 start) {
    std::shared_lock lock(rt->guard);
    if (!rt->rules.interested(count)) return false;
    auto found = rt->commands.find(cmd);
    if (found == rt->commands.end()) return false;
    const auto &s = found->second;
    const u32 width = s.type == VK_INDEX_TYPE_UINT16 ? 2 : s.type == VK_INDEX_TYPE_UINT32 ? 4 : 0;
    auto ib = rt->buffers.find(s.ib.buffer);
    if (!width || ib == rt->buffers.end()) return false;
    auto mapping = rt->mapped.find(ib->second.memory);
    if (mapping == rt->mapped.end()) { ++rt->unmapped; return false; }
    const auto &m = mapping->second;
    const auto offset = s.ib.offset + uint64_t(first) * width, bytes = uint64_t(count) * width;
    if (offset > ib->second.size || bytes > ib->second.size - offset || ib->second.offset + offset < m.offset) return false;
    const auto pos = ib->second.offset + offset - m.offset;
    if (pos > m.size || bytes > m.size - pos) return false;
    ++rt->tested;
    const auto hash = ef::crc32c(m.data + pos, bytes);
    if (auto *test = rt->rules.pending_match(hash, count, first)) {
        ++rt->candidates;
        if (test->callback) ++rt->callbacks;
        return false;
    }
    auto *rule = rt->rules.match(hash, count, first);
    if (!rule) return false;
    if (!rule->replacement) { ++rt->skipped; return true; }
    auto mesh = rt->meshes.find(rule);
    auto pipeline = rt->pipelines.find(s.pipeline);
    if (mesh == rt->meshes.end() || pipeline == rt->pipelines.end() || !pipeline->second.fixed ||
        s.dynamicBindings || mesh->second.stride != pipeline->second.stride) {
        ++rt->unavailable;
        return false;
    }
    const auto &model = mesh->second;
    for (size_t i = 0; i < model.vb.size(); ++i)
        if (model.vb[i] && !s.vb[i].buffer) return false;
    const State saved = s;
    const Mesh draw = model;
    lock.unlock();
    const VkDeviceSize zero = 0;
    for (u32 i = 0; i < draw.vb.size(); ++i)
        if (draw.vb[i]) api.CmdBindVertexBuffers(cmd, i, 1, &draw.vb[i], &zero);
    api.CmdBindIndexBuffer(cmd, draw.ib.buffer, 0, draw.type);
    api.CmdDrawIndexed(cmd, draw.draw.count, instances, draw.draw.first, draw.draw.base, start);
    api.CmdBindIndexBuffer(cmd, saved.ib.buffer, saved.ib.offset, saved.type);
    for (u32 i = 0; i < draw.vb.size(); ++i)
        if (draw.vb[i]) api.CmdBindVertexBuffers(cmd, i, 1, &saved.vb[i].buffer, &saved.vb[i].offset);
    ++rt->replaced;
    return true;
}
void VKAPI_CALL onCmdDrawIndexed(VkCommandBuffer cmd, u32 count, u32 instances, u32 first, int base, u32 start) {
    ++rt->draws;
    if (!count || !instances || !active.load() || !replace(cmd, count, instances, first, start))
        api.CmdDrawIndexed(cmd, count, instances, first, base, start);
}
VkResult VKAPI_CALL onQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info) {
    ++rt->presents;
    {
        std::unique_lock lock(rt->guard);
        log_frame();
    }
    return api.QueuePresentKHR(queue, info);
}
}

namespace {
PFN_vkVoidFunction intercept(const char *name, PFN_vkVoidFunction real) {
    if (!real) return nullptr;
#define ENTRY(fn) if (api.fn && !std::strcmp(name, "vk" #fn)) return reinterpret_cast<PFN_vkVoidFunction>(&on##fn);
    ENTRY(CreateDevice)
    ENTRY(DestroyDevice)
    ENTRY(CreateBuffer)
    ENTRY(DestroyBuffer)
    ENTRY(BindBufferMemory)
    ENTRY(BindBufferMemory2)
    ENTRY(MapMemory)
    ENTRY(MapMemory2)
    ENTRY(UnmapMemory)
    ENTRY(UnmapMemory2)
    ENTRY(FreeMemory)
    ENTRY(BeginCommandBuffer)
    ENTRY(AllocateCommandBuffers)
    ENTRY(FreeCommandBuffers)
    ENTRY(DestroyCommandPool)
    ENTRY(CreateGraphicsPipelines)
    ENTRY(DestroyPipeline)
    ENTRY(CmdBindPipeline)
    ENTRY(CmdBindIndexBuffer)
    ENTRY(CmdBindIndexBuffer2)
    ENTRY(CmdBindVertexBuffers)
    ENTRY(CmdBindVertexBuffers2)
    ENTRY(CmdDrawIndexed)
    ENTRY(QueuePresentKHR)
#undef ENTRY
    return real;
}

PFN_vkVoidFunction VKAPI_CALL device_proc(VkDevice d, const char *name) {
    auto real = api.device(d, name);
    return d && d == active.load() ? intercept(name, real) : real;
}
PFN_vkVoidFunction VKAPI_CALL instance_proc(VkInstance i, const char *name) {
    auto real = api.instance(i, name);
    if (real && !std::strcmp(name, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(device_proc);
    return intercept(name, real);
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
    rt->log << "EF-Vulkan-Libs ready" << std::endl;
    return true;
}
