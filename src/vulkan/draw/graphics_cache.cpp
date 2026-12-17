#include "graphics_cache.h"
#include "efmi/rules.h"
#include "vulkan/resources/descriptors.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <thread>

namespace ef::vk {
struct PipelineExport {
    std::atomic_bool complete{};
    size_t bytes{};
    u32 checksum{};
    const char *status="unavailable";
    std::jthread worker;
};

namespace {
namespace fs=std::filesystem;
using Blob=std::vector<unsigned char>;
constexpr size_t limit=64u<<20;
constexpr u32 signature=0x31434645; // EFC1
struct Stamp {
    u32 magic,driver,bytes,crc;
};
static_assert(sizeof(VkPipelineCacheHeaderVersionOne)==32 && sizeof(Stamp)==16);

bool matches(const GraphicsCache &owner,const Blob &bytes) {
    return bytes.size()>sizeof(owner.expected) &&
           !std::memcmp(bytes.data(),&owner.expected,sizeof(owner.expected));
}

const char *load(GraphicsCache &owner,Blob &data) {
    std::ifstream file(owner.file,std::ios::binary|std::ios::ate);
    if (!file) return "empty";
    const auto size=file.tellg();
    if (size<0 || size>std::streamoff(limit+sizeof(Stamp))) return "size";
    file.seekg(0);
    Stamp stamp{};
    if (!file.read(reinterpret_cast<char *>(&stamp),sizeof(stamp)) || stamp.magic!=signature ||
        stamp.bytes>limit || stamp.bytes+sizeof(stamp)!=size_t(size)) return "invalid";
    if (stamp.driver!=owner.driver) return "driver";
    Blob payload(stamp.bytes);
    if (!file.read(reinterpret_cast<char *>(payload.data()),stamp.bytes) ||
        !matches(owner,payload)) return "device";
    if (crc32c(payload.data(),payload.size())!=stamp.crc) return "checksum";
    data.swap(payload);
    owner.checksum=stamp.crc;
    return "restored";
}

bool publish(const fs::path &file,const Stamp &stamp,const Blob &data) {
    std::error_code ec;
    fs::create_directories(file.parent_path(),ec);
    if (ec) return false;
    auto tmp=file;
    tmp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    const auto out=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (out==INVALID_HANDLE_VALUE) return false;
    DWORD n{};
    const bool complete=WriteFile(out,&stamp,sizeof(stamp),&n,nullptr) && n==sizeof(stamp) &&
        WriteFile(out,data.data(),stamp.bytes,&n,nullptr) && n==stamp.bytes;
    const bool closed=CloseHandle(out)!=0;
    if (complete && closed) {
        // Another process can be reading the previous complete cache.
        // Only the writer retries, never the thread recording draws.
        for (DWORD wait=2;;wait*=2) {
            if (MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
            const auto error=GetLastError();
            if (wait>32 || (error!=ERROR_SHARING_VIOLATION && error!=ERROR_LOCK_VIOLATION &&
                            error!=ERROR_ACCESS_DENIED)) break;
            Sleep(wait);
        }
    }
    DeleteFileW(tmp.c_str());
    return false;
}

const char *save(const GraphicsCache &owner,VkDevice device,size_t &bytes,u32 &crc) {
    if (owner.query(device,owner.handle,&bytes,nullptr)!=VK_SUCCESS) return "query";
    if (bytes<=sizeof(owner.expected)) return "size";
    // vkGetPipelineCacheData produces a valid subset for a bounded request.
    // Never truncate opaque bytes ourselves or assume the driver filled it.
    const bool capped=bytes>limit;
    bytes=std::min(bytes,limit);
    Blob data(bytes);
    const auto status=owner.query(device,owner.handle,&bytes,data.data());
    if ((status!=VK_SUCCESS && !(capped && status==VK_INCOMPLETE)) || bytes>data.size()) return "incomplete";
    data.resize(bytes);
    if (!matches(owner,data)) return "incomplete";
    crc=crc32c(data.data(),bytes);
    if (owner.loadedBytes==bytes && owner.checksum==crc) return "unchanged";
    if (!publish(owner.file,{signature,owner.driver,u32(bytes),crc},data)) return "unwritable";
    return capped?"capped":"saved";
}
}

VkPipelineCache GraphicsCache::edited(VkPipelineCache supplied,std::span<const VkGraphicsPipelineCreateInfo> batch,
                                      const DescriptorState &shaders) const {
    // The caller's original pipeline keys cannot describe a substituted
    // fragment shader. Route only complete edited batches. Never split a
    // call, import a caller cache or intercept creation feedback.
    if (!supplied || !handle || batch.empty() || !select(nullptr,batch)) return supplied;
    for (const auto &info:batch) {
        if (!info.pStages || !info.stageCount) return supplied;
        bool changed=false;
        for (const auto &stage:std::span(info.pStages,info.stageCount)) {
            if (stage.pNext || stage.flags) return supplied;
            if (stage.stage!=VK_SHADER_STAGE_FRAGMENT_BIT) continue;
            auto item=shaders.graphicsShaders.find(stage.module);
            if (item==shaders.graphicsShaders.end() || !item->second || !item->second->visibilityEdit) return supplied;
            changed=true;
        }
        if (!changed) return supplied;
    }
    return handle;
}

void GraphicsCache::start(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceProperties &p,
                          const std::filesystem::path &base,std::ostream &log) {
    if (!get) return;
    auto create=reinterpret_cast<PFN_vkCreatePipelineCache>(get(device,"vkCreatePipelineCache"));
    destroy=reinterpret_cast<PFN_vkDestroyPipelineCache>(get(device,"vkDestroyPipelineCache"));
    query=reinterpret_cast<PFN_vkGetPipelineCacheData>(get(device,"vkGetPipelineCacheData"));
    if (!create || !destroy) return;
    driver=p.driverVersion;
    expected={sizeof(expected),VK_PIPELINE_CACHE_HEADER_VERSION_ONE,p.vendorID,p.deviceID};
    std::memcpy(expected.pipelineCacheUUID,p.pipelineCacheUUID,VK_UUID_SIZE);
    Blob data;
    const char *status="memory";
    if (query && !base.empty()) {
        try {
            file=base/"ShaderCache"/"EF-Vulkan-Libs"/"graphics.vkcache";
            status=load(*this,data);
        } catch (...) {status="unreadable";}
    }
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    if (!data.empty()) {
        info.initialDataSize=data.size();
        info.pInitialData=data.data();
        if (create(device,&info,nullptr,&handle)==VK_SUCCESS && handle) loadedBytes=u32(data.size());
        else {status="rejected";handle=nullptr;}
    }
    if (!handle) {
        info.initialDataSize=0;
        info.pInitialData=nullptr;
        if (create(device,&info,nullptr,&handle)!=VK_SUCCESS) handle=nullptr;
    }
    log<<"Graphics cache load="<<(handle?status:"unavailable")<<" bytes="<<loadedBytes<<'\n';
}

void GraphicsCache::collect(std::ostream &log) {
    const auto &job=*pending;
    const auto status=std::string_view(job.status);
    if (status=="saved" || status=="capped" || status=="unchanged") {
        loadedBytes=u32(job.bytes);
        checksum=job.checksum;
    } else used=true;
    log<<"Graphics cache checkpoint="<<status<<" bytes="<<job.bytes<<'\n';
    pending.reset();
}

void GraphicsCache::checkpoint(VkDevice device,std::ostream &log,uint64_t nowMs) {
    // Some hosts exit without destroying the device. Save dirty intervals
    // while the cache is live. Only the worker reads the driver blob, and
    // a later creation sets used again even if a save is already in flight.
    if (pending) {
        if (!pending->complete.load()) return;
        collect(log);
    }
    if (!used || !handle || !query || file.empty() || nowMs<nextExport) return;
    nextExport=nowMs+30000;
    try {
        auto job=std::make_shared<PipelineExport>();
        job->worker=std::jthread([this,device,out=job.get()] {
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            try {out->status=save(*this,device,out->bytes,out->checksum);} catch (...) {}
            out->complete.store(true);
        });
        pending=std::move(job);
        used=false;
    } catch (...) { /* Retry on a later interval or at shutdown. */ }
}

void GraphicsCache::close(VkDevice device,std::ostream &log) {
    if (pending) {
        pending->worker.join();
        collect(log);
    }
    if (handle && used && query && !file.empty()) {
        size_t bytes{};
        u32 crc{};
        const char *status="unavailable";
        try {status=save(*this,device,bytes,crc);} catch (...) {}
        log<<"Graphics cache store="<<status<<" bytes="<<bytes<<std::endl;
    }
    if (handle) destroy(device,handle,nullptr);
    *this={};
}
} // namespace ef::vk
