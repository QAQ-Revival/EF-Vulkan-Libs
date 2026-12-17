#include "vulkan/draw/graphics_cache.h"
#include <windows.h>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>

namespace fs=std::filesystem;
namespace {
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<" "<<#x<<"\n";return 1;}} while(0)
using Bytes=std::vector<unsigned char>;
Bytes payload;
unsigned restores{},cold{},released{};
bool reject{},incomplete{},overBudget{};
const auto ours=reinterpret_cast<VkPipelineCache>(123);
VkResult VKAPI_CALL create(VkDevice,const VkPipelineCacheCreateInfo *info,const VkAllocationCallbacks *,VkPipelineCache *cache) {
    if (info->initialDataSize) {
        ++restores;
        if (reject || info->initialDataSize!=payload.size() || std::memcmp(payload.data(),info->pInitialData,payload.size()))
            return VK_ERROR_INITIALIZATION_FAILED;
    } else ++cold;
    *cache=ours;
    return VK_SUCCESS;
}
VkResult VKAPI_CALL query(VkDevice,VkPipelineCache cache,size_t *size,void *bytes) {
    if (cache!=ours) return VK_ERROR_INITIALIZATION_FAILED;
    if (!bytes) {*size=overBudget?128u<<20:payload.size();return VK_SUCCESS;}
    if (incomplete || *size<payload.size()) return VK_INCOMPLETE;
    if (overBudget && *size>(64u<<20)) return VK_ERROR_OUT_OF_HOST_MEMORY;
    std::memcpy(bytes,payload.data(),payload.size());
    *size=payload.size();
    return overBudget?VK_INCOMPLETE:VK_SUCCESS;
}
void VKAPI_CALL destroy(VkDevice,VkPipelineCache cache,const VkAllocationCallbacks *) {released+=cache==ours;}
PFN_vkVoidFunction VKAPI_CALL get(VkDevice,const char *name) {
    if (!std::strcmp(name,"vkCreatePipelineCache")) return reinterpret_cast<PFN_vkVoidFunction>(create);
    if (!std::strcmp(name,"vkGetPipelineCacheData")) return reinterpret_cast<PFN_vkVoidFunction>(query);
    if (!std::strcmp(name,"vkDestroyPipelineCache")) return reinterpret_cast<PFN_vkVoidFunction>(destroy);
    return nullptr;
}
Bytes read(const fs::path &file) {
    std::ifstream in(file,std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>{in},{});
}
void write(const fs::path &file,const Bytes &bytes) {
    std::ofstream(file,std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()),bytes.size());
}
}

int main() {
    const auto root=fs::path("cache-case")/std::to_string(GetCurrentProcessId());
    ef::vk::GraphicsCache cache;
    VkPhysicalDeviceProperties gpu{};
    gpu.driverVersion=31;gpu.vendorID=123;gpu.deviceID=42;gpu.pipelineCacheUUID[0]=7;
    std::ostringstream log;
    auto begin=[&]{cache.start(nullptr,get,gpu,root,log);};
    auto close=[&]{cache.close(nullptr,log);};
    begin();
    CHECK(cache.handle && !cache.loadedBytes && !restores && cold==1);
    const auto file=cache.file;
    payload.resize(sizeof(cache.expected)+24,5);
    std::memcpy(payload.data(),&cache.expected,sizeof(cache.expected));
    cache.recorded(reinterpret_cast<VkPipelineCache>(11));
    close();
    CHECK(!fs::exists(file) && released==1 && !cache.handle);
    begin();cache.recorded(ours);close();
    const auto valid=read(file);
    CHECK(valid.size()>payload.size());
    begin();
    CHECK(restores==1 && cache.loadedBytes==payload.size());
    cache.recorded(ours);close();
    CHECK(log.str().find("store=unchanged")!=std::string::npos);
    reject=true;
    begin();
    CHECK(cache.handle && restores==2 && cold==3 && !cache.loadedBytes);
    close();reject=false;
    gpu.driverVersion++;
    begin();close();
    gpu.driverVersion--;gpu.pipelineCacheUUID[0]++;
    begin();close();
    gpu.pipelineCacheUUID[0]--;gpu.deviceID++;
    begin();close();gpu.deviceID--;
    CHECK(restores==2 && cold==6);
    auto corrupt=valid;corrupt.back()^=1;
    write(file,corrupt);begin();close();
    corrupt.resize(9);
    write(file,corrupt);begin();close();
    CHECK(restores==2 && cold==8);
    write(file,valid);
    begin();cache.recorded(ours);
    incomplete=true;
    close();
    CHECK(read(file)==valid && restores==3 && !cache.handle && !cache.used);
    incomplete=false;overBudget=true;
    begin();cache.recorded(ours);
    payload.back()=6;
    close();
    CHECK(log.str().find("store=capped")!=std::string::npos);
    begin();
    CHECK(cache.loadedBytes==payload.size() && restores==5);
    close();
    overBudget=false;
    begin();
    payload.back()=7;
    // An overlapping cache reader can deny replacement briefly.
    auto reader=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(reader!=INVALID_HANDLE_VALUE);
    cache.recorded(ours);
    cache.checkpoint(nullptr,log,10);
    CHECK(cache.pending && !cache.used);
    cache.recorded(ours);
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    CHECK(CloseHandle(reader));
    for (int i=0;cache.pending && i<2000;++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        cache.checkpoint(nullptr,log,20);
    }
    auto saved=read(file);
    CHECK(!cache.pending && cache.used && saved.size()==valid.size() && saved.back()==7);
    CHECK(log.str().find("checkpoint=saved")!=std::string::npos);
    payload.back()=8;
    cache.checkpoint(nullptr,log,30009);
    CHECK(!cache.pending && cache.used);
    cache.checkpoint(nullptr,log,30010);
    CHECK(cache.pending && !cache.used);
    close();
    saved=read(file);
    CHECK(!cache.pending && !cache.handle && saved.size()==valid.size() && saved.back()==8);
    // A persistent lock must never turn replacement into delete + rewrite.
    begin();
    reader=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                       nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(reader!=INVALID_HANDLE_VALUE);
    payload.back()=9;
    cache.recorded(ours);
    close();
    CHECK(CloseHandle(reader));
    CHECK(read(file)==saved && log.str().find("store=unwritable")!=std::string::npos);
    fs::remove(file);
    fs::remove(file.parent_path());
    fs::remove(file.parent_path().parent_path());
    fs::remove(root);
    return 0;
}
