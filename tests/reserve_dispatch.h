#pragma once
#include "vulkan/ttl/reserve.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace reserve_test {
using U=std::uint32_t;
using namespace ef;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)

struct Spy {
    U commands{},allocations{},pools{},images{},sets{},fail{},updates{},draws{},copies{},layers{};
    U loads{},bound{},enter{},leave{},capacity{};
    std::array<std::array<VkImageView,2>,8192> framebufferViews{};
    std::array<VkImageView,16> expected{};
    bool exact=true,failPool{};
    std::uintptr_t next=32;
    std::array<U,8192> kind{};
    template<typename T> T handle() {return reinterpret_cast<T>(next++);}
    template<typename T> U &role(T item) {return kind[reinterpret_cast<std::uintptr_t>(item)];}
    void reset() {
        commands=allocations=sets=fail=updates=draws=copies=layers=loads=bound=enter=leave=capacity=0;
        exact=true;failPool=false;
    }
};
inline Spy spy;
template<class Signature> struct Command;
template<typename... Args> struct Command<void(VKAPI_PTR *)(Args...)> {
    static void VKAPI_CALL call(Args...) {++spy.commands;}
};
template<class Info,class Handle>
VkResult VKAPI_CALL create(VkDevice,const Info *info,const VkAllocationCallbacks *,Handle *out) {
    ++spy.allocations;
    if constexpr (std::is_same_v<Info,VkDescriptorPoolCreateInfo>) {
        if (spy.failPool) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        ++spy.pools;spy.capacity=info->maxSets;
        spy.exact&=info->poolSizeCount==2 && info->pPoolSizes[0].descriptorCount==info->maxSets-1 &&
                   info->pPoolSizes[1].descriptorCount==3*(info->maxSets-1)+ttl::descriptorsPerDraw;
    }
    *out=spy.handle<Handle>();
    if constexpr (std::is_same_v<Info,VkImageCreateInfo>) ++spy.images;
    if constexpr (std::is_same_v<Info,VkFramebufferCreateInfo>) {
        spy.exact&=info->attachmentCount==2;
        spy.framebufferViews[reinterpret_cast<std::uintptr_t>(*out)]={info->pAttachments[0],info->pAttachments[1]};
    }
    if constexpr (std::is_same_v<Info,VkRenderPassCreateInfo>)
        spy.role(*out)=info->pAttachments[0].loadOp==VK_ATTACHMENT_LOAD_OP_LOAD;
    return VK_SUCCESS;
}
template<class Handle> void VKAPI_CALL drop(VkDevice,Handle,const VkAllocationCallbacks *) {
    if constexpr (std::is_same_v<Handle,VkDescriptorPool>) --spy.pools;
    if constexpr (std::is_same_v<Handle,VkImage>) --spy.images;
}
inline void VKAPI_CALL requirements(VkDevice,VkImage,VkMemoryRequirements *out) {*out={4096,256,1};}
inline VkResult VKAPI_CALL bind(VkDevice,VkImage,VkDeviceMemory,VkDeviceSize) {return VK_SUCCESS;}
inline VkResult VKAPI_CALL pipelines(VkDevice,VkPipelineCache,U count,const VkGraphicsPipelineCreateInfo *p,
                                    const VkAllocationCallbacks *,VkPipeline *out) {
    ++spy.allocations;
    for (U i=0;i<count;++i) {
        out[i]=spy.handle<VkPipeline>();
        const auto &b=*p[i].pColorBlendState;
        const auto back=p[i].pRasterizationState->cullMode==VK_CULL_MODE_FRONT_BIT;
        const auto alpha=b.pAttachments[0].colorWriteMask==VK_COLOR_COMPONENT_A_BIT;
        if (b.attachmentCount==2) {
            const auto &z=*p[i].pDepthStencilState;
            spy.exact&=z.depthTestEnable && bool(z.depthWriteEnable)==!alpha &&
                z.depthCompareOp==(alpha?VK_COMPARE_OP_EQUAL:VK_COMPARE_OP_GREATER_OR_EQUAL);
        }
        spy.role(out[i])=b.attachmentCount==1?4u:2u*U(back)+U(alpha);
    }
    return VK_SUCCESS;
}
inline VkResult VKAPI_CALL allocate(VkDevice,const VkDescriptorSetAllocateInfo *i,VkDescriptorSet *out) {
    ++spy.allocations;
    if (++spy.sets==spy.fail) return VK_ERROR_OUT_OF_POOL_MEMORY;
    for (U j=0;j<i->descriptorSetCount;++j) out[j]=spy.handle<VkDescriptorSet>();
    return VK_SUCCESS;
}
inline void VKAPI_CALL update(VkDevice,U n,const VkWriteDescriptorSet *w,U,const VkCopyDescriptorSet *) {
    ++spy.updates;
    spy.exact&=n==3;
    if (w[0].descriptorType==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) {
        spy.exact&=w[0].descriptorCount==8 && w[1].descriptorCount==8 && w[2].descriptorCount==1;
        for (U k=0;k<16;++k) spy.expected[k]=w[k/8].pImageInfo[k%8].imageView;
    }
    for (U i=0;i<n;++i) if (w[i].pImageInfo)
        for (U j=0;j<w[i].descriptorCount;++j) spy.exact&=w[i].pImageInfo[j].imageView!=VK_NULL_HANDLE;
}
inline void VKAPI_CALL begin(VkCommandBuffer,const VkRenderPassBeginInfo *info,VkSubpassContents) {
    ++spy.commands;
    spy.loads+=spy.role(info->renderPass);
    spy.exact&=info->framebuffer && info->clearValueCount==(spy.role(info->renderPass)?0u:2u);
    const U face=2*std::min(spy.draws/4,3u)+(spy.draws%4==0?1u:0u);
    const auto &views=spy.framebufferViews[reinterpret_cast<std::uintptr_t>(info->framebuffer)];
    spy.exact&=views[0]==spy.expected[face] && views[1]==spy.expected[face+8];
}
inline void VKAPI_CALL use(VkCommandBuffer,VkPipelineBindPoint,VkPipeline pipeline) {
    ++spy.commands;spy.bound=spy.role(pipeline);
}
inline void VKAPI_CALL indexed(VkCommandBuffer,U count,U instances,U first,std::int32_t base,U start) {
    constexpr U phases[]={2,3,0,1};
    ++spy.commands;
    const U item=spy.draws/4;
    spy.exact&=spy.bound==phases[spy.draws%4] && count==3*(item+1) &&
        instances==1 && first==item*6 && !base && start==item+2;
    ++spy.draws;
}
inline void VKAPI_CALL push(VkCommandBuffer,VkPipelineLayout,VkShaderStageFlags,U,U,const void *p) {
    ++spy.commands;std::memcpy(&spy.layers,p,sizeof(U));
}
inline void VKAPI_CALL finalDraw(VkCommandBuffer,U count,U instances,U,U) {
    ++spy.commands;spy.exact&=spy.bound==4 && count==3 && instances==1 && spy.enter==1 && !spy.leave;
}
inline void VKAPI_CALL copy(VkCommandBuffer,VkImage,VkImageLayout,VkImage,VkImageLayout,U,const VkImageCopy *) {
    ++spy.commands;++spy.copies;
}
inline PFN_vkVoidFunction VKAPI_CALL get(VkDevice,const char *name) {
#define PROC(key,fn) if (std::strcmp(name,"vk" #key)==0) return reinterpret_cast<PFN_vkVoidFunction>(static_cast<PFN_vk##key>(fn))
#define OBJECT(t) PROC(Create##t,create);PROC(Destroy##t,drop)
#define CMD(t) PROC(t,Command<PFN_vk##t>::call)
    OBJECT(Image);OBJECT(ImageView);OBJECT(RenderPass);OBJECT(Framebuffer);OBJECT(ShaderModule);
    OBJECT(PipelineLayout);OBJECT(DescriptorSetLayout);OBJECT(DescriptorPool);
    PROC(GetImageMemoryRequirements,requirements);PROC(BindImageMemory,bind);PROC(AllocateMemory,create);
    PROC(FreeMemory,drop);PROC(CreateGraphicsPipelines,pipelines);PROC(DestroyPipeline,drop);
    PROC(AllocateDescriptorSets,allocate);PROC(UpdateDescriptorSets,update);
    PROC(CmdBeginRenderPass,begin);PROC(CmdBindPipeline,use);PROC(CmdDrawIndexed,indexed);PROC(CmdDraw,finalDraw);
    PROC(CmdCopyImage,copy);PROC(CmdPushConstants,push);
    CMD(CmdPipelineBarrier);CMD(CmdSetViewport);CMD(CmdSetScissor);CMD(CmdEndRenderPass);
    CMD(CmdBindDescriptorSets);CMD(CmdBindIndexBuffer);CMD(CmdBindVertexBuffers);
#undef CMD
#undef OBJECT
#undef PROC
    return nullptr;
}
}
