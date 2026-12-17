#include "indirect_capture.h"
#include "vulkan/runtime_state.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace ef::vk {
namespace {
constexpr u32 capacity=8192, maxBatch=32, complete=0x46564b31;
constexpr u32 prefix=8; // submission marker and optional GPU count
std::atomic_uint allocated{}; // Updates under the guard, cheap check at pass end.

struct Request {
    Bound args,counter;
    uint64_t serial{},counterSerial{},pass{};
    u32 offset{},maximum{},sampled{},width{},stride{};
    bool indexed{},recorded{};
    DrawSelector selector;
    std::string context;
};

uint64_t readable(Bound b,VkDeviceSize length) {
    auto found=rt->buffers.find(b.buffer);
    if (found==rt->buffers.end()) return 0;
    const auto &r=found->second;
    return r.sampleIndirect && r.memory && !(b.offset%4) && b.offset<=r.size &&
           length<=r.size-b.offset?r.serial:0;
}

u32 load(const unsigned char *data) {
    u32 n;
    std::memcpy(&n,data,sizeof(n));
    return n;
}
void report(const Request &q,const unsigned char *data) {
    if (!q.recorded || load(data)!=complete) return;
    const auto count=q.counter.buffer?std::min(q.maximum,load(data+4)):q.maximum;
    const auto &f=q.selector;
    if (!count && !f.count && !f.instances && !f.first && !f.start && !f.base)
        rt->log<<q.context<<" draws=0 sampled=0\n";
    for (u32 i=0;i<std::min(q.sampled,count);++i) {
        auto bytes=data+prefix+i*q.width;
        const u32 vertices=load(bytes),instances=load(bytes+4),first=load(bytes+8);
        const int base=q.indexed?std::bit_cast<int>(load(bytes+12)):0;
        const auto start=load(bytes+q.width-4);
        if ((f.count && *f.count!=vertices) || (f.instances && *f.instances!=instances) ||
            (f.first && *f.first!=first) || (f.start && *f.start!=start) || (f.base && *f.base!=base)) continue;
        rt->log<<q.context<<" draws="<<count<<" sampled="<<std::min(q.sampled,count)<<" indirect="<<i
               <<" args=b"<<q.serial<<'/'<<q.args.offset+VkDeviceSize(i)*q.stride<<'/'<<q.width
               <<" count="<<vertices<<" instances="<<instances<<" first="<<first<<" base="<<base
               <<" start="<<start<<'\n';
    }
}
}

struct ArgumentCapture {
    VkBuffer stage{};
    VkDeviceMemory memory{};
    unsigned char *mapped{};
    u32 used{};
    size_t next{};
    std::vector<Request> requests;

    ~ArgumentCapture() {
        auto device=rt->device;
        if (mapped) api.UnmapMemory(device,memory);
        if (stage) api.DestroyBuffer(device,stage,nullptr);
        if (memory) api.FreeMemory(device,memory,nullptr);
        if (mapped) --allocated;
    }
    bool allocate() {
        if (allocated>=64) return false;
        auto device=rt->device;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=capacity;ci.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkBuffer b{};
        if (api.CreateBuffer(device,&ci,nullptr,&b)!=VK_SUCCESS) return false;
        stage=b;
        VkMemoryRequirements req{};
        api.GetBufferMemoryRequirements(device,b,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        constexpr auto host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        const auto &m=rt->memory;
        for (u32 i=0;i<m.memoryTypeCount;++i) {
            if (!(req.memoryTypeBits&(1u<<i)) || (m.memoryTypes[i].propertyFlags&host)!=host) continue;
            ai.memoryTypeIndex=i;
            VkDeviceMemory mem{};
            if (api.AllocateMemory(device,&ai,nullptr,&mem)==VK_SUCCESS) {memory=mem;break;}
        }
        if (!memory || api.BindBufferMemory(device,b,memory,0)!=VK_SUCCESS) return false;
        void *ptr{};
        if (api.MapMemory(device,memory,0,capacity,0,&ptr)!=VK_SUCCESS) return false;
        mapped=static_cast<unsigned char *>(ptr);
        std::memset(mapped,0,capacity);
        ++allocated;
        return true;
    }
};

bool has_indirect_samples() noexcept {
    return allocated.load(std::memory_order_relaxed)!=0;
}

void sample_indirect(VkCommandBuffer cmd,const CommandState &s,Bound args,Bound counter,
                     u32 maximum,u32 stride,bool indexed) noexcept {
    try {
        const auto *f=rt->hunting.arguments();
        if (!f || !s.probePrimary || !s.probePass || !s.huntRecording || !maximum ||
            f->ib || (f->base && !indexed) || (f->indexed && *f->indexed!=indexed) ||
            !api.CmdCopyBuffer || !api.CmdPipelineBarrier || !api.CmdFillBuffer) return;
        auto found=rt->pipelines.find(s.pipeline);
        if (found==rt->pipelines.end() || !f->matches(s,found->second)) return;
        const auto &p=found->second;
        const auto width=u32(indexed?sizeof(VkDrawIndexedIndirectCommand):sizeof(VkDrawIndirectCommand));
        if (maximum>1 && (stride<width || stride%4)) return;
        const auto serial=readable(args,VkDeviceSize(maximum-1)*stride+width);
        const auto counterSerial=counter.buffer?readable(counter,4):0;
        if (!serial || (counter.buffer && !counterSerial)) return;
        auto &owner=rt->recordings[cmd].arguments;
        if (!owner) {
            auto fresh=std::make_shared<ArgumentCapture>();
            if (!fresh->allocate()) return;
            owner=std::move(fresh);
        }
        auto &batch=*owner;
        if (batch.used+prefix+width>capacity) return;
        const auto n=rt->hunting.reserve_arguments(std::min({maximum,maxBatch,(capacity-batch.used-prefix)/width}));
        if (!n) return;
        std::ostringstream out;
        out<<"hunt arguments frame="<<rt->frame<<" recording="<<s.huntRecording<<" pass="<<s.passScope.serial
           <<" batch="<<batch.requests.size()+1<<" kind="<<(indexed?"indexed":"direct")<<" observed=passEnd";
        if (p.vs.stage) out<<" vs="<<std::hex<<p.vs.fingerprint<<std::dec;
        if (p.ps.stage) out<<" ps="<<std::hex<<p.ps.fingerprint<<std::dec;
        if (p.vs.moduleHash) out<<" vsHash="<<std::hex<<std::setfill('0')<<std::setw(16)<<p.vs.moduleHash<<std::dec;
        if (p.ps.moduleHash) out<<" psHash="<<std::hex<<std::setfill('0')<<std::setw(16)<<p.ps.moduleHash<<std::dec;
        if (counter.buffer) out<<" counter=b"<<counterSerial<<'/'<<counter.offset<<"/4";
        const auto &t=s.dynamicTargets.known?s.dynamicTargets:p.targets;
        const auto size=s.dynamicTargets.known?s.dynamicExtent:s.framebuffer?s.framebuffer->extent:VkExtent2D{};
        if (t.known) out<<" outputs="<<t.colors;
        if (size.width && size.height) out<<" width="<<size.width<<" height="<<size.height;
        batch.requests.push_back({args,counter,serial,counterSerial,s.passScope.serial,batch.used,maximum,
                                  n,width,stride,indexed,false,*f,out.str()});
        batch.used+=prefix+width*n;
    } catch (...) { /* Failure to collect a sample must leave the original command intact. */ }
}

void finish_indirect(VkCommandBuffer cmd,Recording &record,const CommandState &s) noexcept {
    if (!record.arguments || !s.probePass) return;
    auto &batch=*record.arguments;
    bool issued=false;
    for (;batch.next<batch.requests.size();++batch.next) {
        auto &q=batch.requests[batch.next];
        if (q.pass!=s.passScope.serial || readable(q.args,VkDeviceSize(q.sampled-1)*q.stride+q.width)!=q.serial ||
            (q.counter.buffer && readable(q.counter,4)!=q.counterSerial)) continue;
        if (!issued) {
            VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            before.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
            before.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   0,1,&before,0,nullptr,0,nullptr);
            issued=true;
        }
        // Skip padding between records, even for a device-supplied stride.
        std::array<VkBufferCopy,maxBatch> copies;
        for (u32 i=0;i<q.sampled;++i)
            copies[i]={q.args.offset+VkDeviceSize(i)*q.stride,q.offset+prefix+i*q.width,q.width};
        api.CmdCopyBuffer(cmd,q.args.buffer,batch.stage,q.sampled,copies.data());
        if (q.counter.buffer) {
            VkBufferCopy copy{q.counter.offset,q.offset+4,4};
            api.CmdCopyBuffer(cmd,q.counter.buffer,batch.stage,1,&copy);
        }
        api.CmdFillBuffer(cmd,batch.stage,q.offset,4,complete);
        q.recorded=true;
    }
    if (issued) {
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        after.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        after.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                               0,1,&after,0,nullptr,0,nullptr);
    }
}

void retire_indirect(Recording &record) noexcept {
    auto batch=std::move(record.arguments);
    if (!batch) return;
    // Only a retired recording can be read. A discarded recording never
    // acquired its marker. No fence, submit or CPU wait is added here.
    try {
        for (const auto &q:batch->requests) report(q,batch->mapped+q.offset);
        rt->log.flush();
    } catch (...) {}
}
} // namespace ef::vk
