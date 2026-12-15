#include "context.h"
#include <windows.h>
#include <fstream>
#include <algorithm>
#include <sstream>

namespace ef {
bool Kernels::Impl::create(Kernel &k,const std::string &source,bool background) {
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
    k.parameters=parameter_reads(words,k.slots);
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
Kernels::Impl::Kernel &Kernels::Impl::program(std::string source,bool background) {
    // Node addresses survive rehash. Keep the registry lock out of
    // HLSL and driver compilation. Only matching programs wait for one
    // another, and only the render thread submits work or updates sets.
    std::unique_lock lock(programMutex);
    auto [entry,added]=programs.try_emplace(std::move(source));
    auto &k=entry->second;
    if (!k.current) {
        k.current=true;
        ++reloadHits;
    }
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
void Kernels::Impl::cancel_prewarm() {
    if (worker.joinable()) {
        worker.request_stop();
        worker.join();
    }
}
void Kernels::Impl::warm(std::vector<std::filesystem::path> files) {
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
} // namespace ef
