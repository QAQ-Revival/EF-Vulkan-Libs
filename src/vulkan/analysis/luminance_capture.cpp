#include "luminance_capture.h"
#include "luminance_shader.h"
#include "hunting.h"
#include "vulkan/runtime_state.h"
#include "shader/shader.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_set>

namespace ef::vk {
namespace {
// A busy frame reads about 55 candidate images in one recording.
constexpr u32 buckets=48,blockWords=128,block=blockWords*4,slots=96;
constexpr u32 belowWord=96,topWord=102,texelWord=103,alphaWord=104,markerWord=127,complete=0x46564b32;
std::atomic_uint live{},buffered{}; // Updates under the guard, cheap check at pass end.

struct Program {
    VkDevice device{};
    VkDescriptorSetLayout sets{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    u32 image{},result{};
    bool tried{};
} program;

bool build_program() {
    if (program.tried) return program.pipeline!=VK_NULL_HANDLE;
    program.tried=true;
    const auto device=program.device=rt->device;
    if (!api.CreateComputePipelines || !api.CmdDispatch || !api.CreateDescriptorPool ||
        block%std::max<VkDeviceSize>(1,rt->storageRefAlignment)) return false;
    std::string error;
    const auto code=ef::compile_hlsl(ef::luminanceShader,VK_SHADER_STAGE_COMPUTE_BIT,error);
    const auto io=ef::reflect(code);
    const ef::Register *image{},*result{};
    for (const auto &b:io.bindings) {
        if (!b.set && b.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) image=&b;
        if (!b.set && b.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) result=&b;
    }
    if (code.empty() || io.bindings.size()!=2 || !image || !result) {
        rt->log<<"Luminance capture unavailable "<<error.substr(0,200)<<std::endl;
        return false;
    }
    program.image=image->binding;program.result=result->binding;
    const VkDescriptorSetLayoutBinding entries[]{
        {program.image,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT},
        {program.result,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    di.bindingCount=2;di.pBindings=entries;
    if (api.CreateDescriptorSetLayout(device,&di,nullptr,&program.sets)!=VK_SUCCESS) return false;
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount=1;li.pSetLayouts=&program.sets;
    if (api.CreatePipelineLayout(device,&li,nullptr,&program.layout)!=VK_SUCCESS) return false;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize=code.size()*4;mi.pCode=code.data();
    VkShaderModule module{};
    if (api.CreateShaderModule(device,&mi,nullptr,&module)!=VK_SUCCESS) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main"};
    ci.layout=program.layout;
    if (api.CreateComputePipelines(device,nullptr,1,&ci,nullptr,&program.pipeline)!=VK_SUCCESS)
        program.pipeline=nullptr;
    api.DestroyShaderModule(device,module,nullptr);
    return program.pipeline!=VK_NULL_HANDLE;
}

bool measurable(const DescriptorState::ImageInfo &im,const DescriptorState::ViewInfo &view,u32 &width,u32 &height) {
    // Uploaded artwork is not a frame result. Rendered and computed images
    // carry attachment or storage usage.
    if (!im.sampleable || !im.singleSample || im.layers!=1 || im.sampledUpload || view.level>=im.mips) return false;
    width=std::max(1u,im.width>>view.level);height=std::max(1u,im.height>>view.level);
    switch (view.format?view.format:im.format) {
    case 2: case 10: case 26: case 24: case 28: case 29: case 87: case 91: return true;
    // A tiny scalar target is usually an exposure or adaptation value.
    case 41: return uint64_t(width)*height<=16;
    default: return false;
    }
}

bool attached(const CommandState &s,const PassTargets &targets,VkImage image) {
    for (u32 i=0;i<targets.slots.size();++i) {
        const auto view=rt->desc.imageViews.find(attachment_view(s,targets,i));
        if (view!=rt->desc.imageViews.end() && view->second.image==image) return true;
    }
    return false;
}

u32 word(const unsigned char *data,u32 index) {
    u32 n;
    std::memcpy(&n,data+size_t(index)*4,sizeof(n));
    return n;
}
void histogram(std::ostream &out,const unsigned char *data,u32 first) {
    u32 begin=buckets,end=0;
    for (u32 i=0;i<buckets;++i) if (word(data,first+i)) {begin=std::min(begin,i);end=i+1;}
    if (begin==buckets) {out<<'-';return;}
    out<<begin<<':';
    for (u32 i=begin;i<end;++i) out<<(i==begin?"":",")<<word(data,first+i);
}
}

struct LuminanceCapture {
    struct Request {
        VkImageView view{};
        VkImage image{};
        uint64_t viewSerial{},imageSerial{},pass{};
        VkImageLayout layout{};
        u32 width{},height{},slot=UINT32_MAX;
        const char *skipped{};
        bool inherited{},adopted{};
        std::string context;
    };
    std::vector<Request> requests;
    VkBuffer work{},stage{};
    VkDeviceMemory workMemory{},stageMemory{};
    const unsigned char *mapped{};
    VkDescriptorPool pool{};
    u32 used{};
    bool cleared{},failed{},counted{};

    LuminanceCapture() {++live;}
    ~LuminanceCapture() {
        const auto device=rt->device;
        if (pool) api.DestroyDescriptorPool(device,pool,nullptr);
        if (mapped) api.UnmapMemory(device,stageMemory);
        for (auto buffer:{work,stage}) if (buffer) api.DestroyBuffer(device,buffer,nullptr);
        for (auto memory:{workMemory,stageMemory}) if (memory) api.FreeMemory(device,memory,nullptr);
        if (counted) --buffered;
        --live;
    }
    bool buffer(VkBufferUsageFlags usage,VkMemoryPropertyFlags wanted,VkBuffer &out,VkDeviceMemory &memory) {
        const auto device=rt->device;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=block*slots;ci.usage=usage;
        if (api.CreateBuffer(device,&ci,nullptr,&out)!=VK_SUCCESS) return false;
        VkMemoryRequirements req{};
        api.GetBufferMemoryRequirements(device,out,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        const auto &m=rt->memory;
        for (u32 i=0;i<m.memoryTypeCount && !memory;++i) {
            if (!(req.memoryTypeBits&(1u<<i)) || (m.memoryTypes[i].propertyFlags&wanted)!=wanted) continue;
            ai.memoryTypeIndex=i;
            if (api.AllocateMemory(device,&ai,nullptr,&memory)!=VK_SUCCESS) memory=nullptr;
        }
        return memory && api.BindBufferMemory(device,out,memory,0)==VK_SUCCESS;
    }
    // Shared counters live in device memory. One copy per pass moves the
    // finished blocks to the host-visible buffer.
    bool allocate() {
        if (failed || buffered>=64 || !build_program()) return !(failed=true);
        counted=true;++buffered;
        constexpr auto host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        failed=!buffer(VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,work,workMemory) ||
               !buffer(VK_BUFFER_USAGE_TRANSFER_DST_BIT,host,stage,stageMemory);
        if (failed) return false;
        void *ptr{};
        if (api.MapMemory(rt->device,stageMemory,0,block*slots,0,&ptr)!=VK_SUCCESS) return !(failed=true);
        mapped=static_cast<const unsigned char *>(ptr);
        std::memset(ptr,0,block*slots);
        const VkDescriptorPoolSize sizes[]{{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,slots},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,slots}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=slots;pi.poolSizeCount=2;pi.pPoolSizes=sizes;
        failed=api.CreateDescriptorPool(rt->device,&pi,nullptr,&pool)!=VK_SUCCESS;
        return !failed;
    }
};

bool has_luminance_requests() noexcept {
    return live.load(std::memory_order_relaxed)!=0;
}

void request_luminance(VkCommandBuffer cmd,const CommandState &s,const GraphicsPipeline &p,
                       const DrawEvent &e,unsigned sequence) noexcept {
    try {
        if (e.count>6 || e.instances!=1 || e.preserved || p.ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT) return;
        const auto &targets=s.dynamicTargets.known?s.dynamicTargets:p.targets;
        const auto pass=s.passScope.serial;
        for (const auto &slot:p.ps.bindings) {
            if ((slot.type!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && slot.type!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) ||
                slot.descriptors!=1 || !slot.float2D()) continue;
            u32 dynamic{};
            const auto *value=descriptor(s,slot,dynamic);
            if (!value) continue;
            const auto view=rt->desc.imageViews.find(value->image.imageView);
            if (view==rt->desc.imageViews.end()) continue;
            const auto image=rt->desc.images.find(view->second.image);
            u32 width{},height{};
            if (image==rt->desc.images.end() || !measurable(image->second,view->second,width,height)) continue;
            auto owner=rt->recordings[cmd].luminance;
            if (owner && std::any_of(owner->requests.begin(),owner->requests.end(),[&](const auto &q) {
                    return q.view==view->first && q.viewSerial==view->second.serial && q.pass==pass;})) continue;
            std::ostringstream out;
            out<<"hunt luminance frame="<<rt->frame<<" recording="<<s.huntRecording<<" pass="<<pass
               <<" seq="<<sequence<<" slot=pst"<<slot.set<<'.'<<slot.binding<<" image=";
            describe_image(out,view->first);
            const auto layout=value->image.imageLayout;
            const char *reason=!s.compute && !s.inherited?"recording":s.compute && !s.measurePass?"pass":
                layout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && layout!=VK_IMAGE_LAYOUT_GENERAL &&
                layout!=VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL?"layout":
                attached(s,targets,view->second.image)?"feedback":
                !rt->hunting.reserve_luminance()?"limit":nullptr;
            if (reason) {rt->hunting.remark(out.str()+" skipped="+reason+'\n');continue;}
            if (!owner) owner=rt->recordings[cmd].luminance=std::make_shared<LuminanceCapture>();
            owner->requests.push_back({view->first,view->second.image,view->second.serial,image->second.serial,pass,
                                       layout,width,height,UINT32_MAX,nullptr,!s.compute,false,out.str()});
        }
    } catch (...) { /* A summary is optional. The draw record is already complete. */ }
}

// A secondary recording inside its parent's pass cannot end that pass.
// Its pending requests move to the recording that does.
void adopt_luminance(VkCommandBuffer cmd,const CommandState &parent,u32 count,const VkCommandBuffer *children) noexcept {
    try {
        for (u32 i=0;i<count;++i) {
            const auto child=rt->recordings.find(children[i]);
            if (child==rt->recordings.end() || children[i]==cmd) continue;
            const auto source=child->second.luminance;
            if (!source) continue;
            for (auto &q:source->requests) {
                if (!q.inherited || q.adopted || q.skipped) continue;
                if (!parent.compute || !parent.measurePass) {q.skipped="parent";continue;}
                auto &owner=rt->recordings[cmd].luminance;
                if (!owner) owner=std::make_shared<LuminanceCapture>();
                auto copy=q;
                copy.inherited=false;
                copy.pass=parent.passScope.serial;
                copy.context+=" parent="+std::to_string(parent.huntRecording)+'/'+std::to_string(copy.pass);
                owner->requests.push_back(std::move(copy));
                q.adopted=true;
            }
        }
    } catch (...) {}
}

void finish_luminance(VkCommandBuffer cmd,Recording &record,const CommandState &s) noexcept {
    if (!record.luminance) return;
    auto &batch=*record.luminance;
    try {
        std::vector<LuminanceCapture::Request *> ready;
        for (auto &q:batch.requests)
            if (!q.inherited && !q.skipped && q.slot==UINT32_MAX && q.pass==s.passScope.serial) ready.push_back(&q);
        if (ready.empty()) return;
        const auto reject=[&](const char *reason) {for (auto *q:ready) q->skipped=reason;};
        if (!s.compute || s.compute->unknown) return reject("bindings");
        if (!s.measurePass) return reject("pass");
        if (!batch.pool && !batch.allocate()) return reject("resources");
        const auto device=rt->device;
        std::vector<VkDescriptorSet> sets;
        std::vector<VkBufferCopy> regions;
        std::vector<const LuminanceCapture::Request *> issued;
        sets.reserve(ready.size());regions.reserve(ready.size());issued.reserve(ready.size());
        for (auto *q:ready) {
            const auto view=rt->desc.imageViews.find(q->view);
            const auto image=rt->desc.images.find(q->image);
            if (view==rt->desc.imageViews.end() || view->second.serial!=q->viewSerial ||
                image==rt->desc.images.end() || image->second.serial!=q->imageSerial) {q->skipped="stale";continue;}
            if (batch.used>=slots) {q->skipped="capacity";continue;}
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool=batch.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&program.sets;
            VkDescriptorSet set{};
            if (api.AllocateDescriptorSets(device,&ai,&set)!=VK_SUCCESS) {q->skipped="resources";continue;}
            const VkDescriptorImageInfo source{nullptr,q->view,q->layout};
            const VkDescriptorBufferInfo result{batch.work,VkDeviceSize(batch.used)*block,block};
            VkWriteDescriptorSet writes[2]{{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
            writes[0].dstSet=writes[1].dstSet=set;
            writes[0].descriptorCount=writes[1].descriptorCount=1;
            writes[0].dstBinding=program.image;writes[0].descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[0].pImageInfo=&source;
            writes[1].dstBinding=program.result;writes[1].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[1].pBufferInfo=&result;
            api.UpdateDescriptorSets(device,2,writes,0,nullptr);
            // The marker word is written separately, after the copy.
            regions.push_back({result.offset,result.offset,markerWord*4});
            sets.push_back(set);
            issued.push_back(q);
            q->slot=batch.used++;
        }
        if (sets.empty()) return;
        // Nothing below can throw. Leave the recording as the game expects it.
        if (!batch.cleared) {
            api.CmdFillBuffer(cmd,batch.work,0,VK_WHOLE_SIZE,0);
            batch.cleared=true;
        }
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0,1,&barrier,0,nullptr,0,nullptr);
        api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,program.pipeline);
        for (size_t i=0;i<sets.size();++i) {
            api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,program.layout,0,1,&sets[i],0,nullptr);
            api.CmdDispatch(cmd,(issued[i]->width+127)/128,(issued[i]->height+127)/128,1);
        }
        barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0,1,&barrier,0,nullptr,0,nullptr);
        api.CmdCopyBuffer(cmd,batch.work,batch.stage,u32(regions.size()),regions.data());
        for (const auto &region:regions) api.CmdFillBuffer(cmd,batch.stage,region.dstOffset+markerWord*4,4,complete);
        // Later writers of the sampled images must also wait for these reads.
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               VK_PIPELINE_STAGE_HOST_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        const auto &trace=*s.compute;
        if (trace.pipeline) api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,trace.pipeline);
        std::array<const ComputeTrace::Set *,8> order{};
        u32 bound=0;
        for (const auto &set:trace.sets)
            if (set.layout && rt->layouts.contains(set.layout) && (!set.registered || rt->desc.sets.contains(set.set)))
                order[bound++]=&set;
        std::sort(order.begin(),order.begin()+bound,[](auto a,auto b){return a->order<b->order;});
        for (u32 i=0;i<bound;++i)
            api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,order[i]->layout,u32(order[i]-trace.sets.data()),
                                      1,&order[i]->set,u32(order[i]->offsets.size()),order[i]->offsets.data());
    } catch (...) { /* Requests not yet issued simply stay unanswered. */ }
}

void retire_luminance(Recording &record) noexcept {
    const auto batch=std::move(record.luminance);
    if (!batch) return;
    // Only a retired recording can be read. No fence, submit or CPU wait
    // is added. A recording that never ran has no completion marker.
    try {
        for (const auto &q:batch->requests) {
            if (q.adopted) continue;
            rt->log<<q.context;
            const auto *data=q.slot==UINT32_MAX?nullptr:batch->mapped+size_t(q.slot)*block;
            if (!data || word(data,markerWord)!=complete) {
                rt->log<<" skipped="<<(q.skipped?q.skipped:data?"discarded":q.inherited?"unadopted":"unfinished")<<'\n';
                continue;
            }
            rt->log<<" texels="<<word(data,texelWord)<<" lumaBelow="<<word(data,belowWord)
                   <<" lumaAbove="<<word(data,belowWord+1)<<" channelBelow="<<word(data,belowWord+2)
                   <<" channelAbove="<<word(data,belowWord+3)<<" negative="<<word(data,belowWord+4)
                   <<" nonfinite="<<word(data,belowWord+5)<<" alphaZero="<<word(data,alphaWord)
                   <<" alphaOne="<<word(data,alphaWord+1);
            std::ostringstream top;
            top<<std::setprecision(9)<<std::bit_cast<float>(word(data,topWord));
            rt->log<<" top="<<top.str()<<" luma=";
            histogram(rt->log,data,0);
            rt->log<<" channel=";
            histogram(rt->log,data,buckets);
            rt->log<<'\n';
        }
        rt->log.flush();
    } catch (...) {}
}

void release_luminance() noexcept {
    if (program.pipeline) api.DestroyPipeline(program.device,program.pipeline,nullptr);
    if (program.layout) api.DestroyPipelineLayout(program.device,program.layout,nullptr);
    if (program.sets) api.DestroyDescriptorSetLayout(program.device,program.sets,nullptr);
    program={};
}

// Once per program and launch, beside the active DLL. Existing files stay.
void save_program(uint64_t hash,std::span<const u32> code,const char *suffix) noexcept {
    static std::unordered_set<uint64_t> saved;
    try {
        if (!hash || code.empty() || code.size()>(1u<<18) || saved.size()>=1024 || !saved.insert(hash).second) return;
        const auto folder=rt->base/"ShaderCache"/"EF-Vulkan-Libs"/"hunting";
        std::error_code failed;
        fs::create_directories(folder,failed);
        std::ostringstream name;
        name<<std::hex<<std::setfill('0')<<std::setw(16)<<hash<<suffix;
        const auto file=folder/name.str();
        if (failed || fs::exists(file,failed)) return;
        std::ofstream(file,std::ios::binary).write(reinterpret_cast<const char *>(code.data()),
                                                   std::streamsize(code.size()*4));
    } catch (...) {}
}

// Keep the fragment programs of the same small screen passes, so a later
// review can read the exact code that produced a measured image.
void save_fragment(const GraphicsPipeline &p,const DrawEvent &e) noexcept {
    if (e.count>6 || e.instances!=1 || e.preserved || !p.ps.moduleHash || !p.pixelSource ||
        p.pixelSource->visibilityEdit) return;
    save_program(p.ps.moduleHash,p.pixelSource->original,".frag.spv");
}

void forget_compute(VkCommandBuffer cmd) {
    if (!active.load(std::memory_order_relaxed) || !rt->hunting.traces_compute()) return;
    std::unique_lock lock(rt->guard);
    const auto state=rt->commands.find(cmd);
    if (state!=rt->commands.end() && state->second.compute) state->second.compute->unknown=true;
}
} // namespace ef::vk
