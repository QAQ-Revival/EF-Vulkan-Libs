#pragma once
#include "replay_data.h"

namespace ttl_test {
struct DispatchSpy {
    static inline unsigned made{},released{};
    static inline bool fail{},unexpected{};
    static inline VkSamplerCreateInfo received{};
    static VkResult VKAPI_CALL create(VkDevice,const VkSamplerCreateInfo *info,const VkAllocationCallbacks *cb,
                                      VkSampler *output) {
        if (cb || info->pNext || info->flags) unexpected=true;
        if (fail) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        received=*info;
        *output=reinterpret_cast<VkSampler>(std::uintptr_t(100+ ++made));
        return VK_SUCCESS;
    }
    static void VKAPI_CALL destroy(VkDevice,VkSampler copy,const VkAllocationCallbacks *cb) {
        if (cb || reinterpret_cast<std::uintptr_t>(copy)<100) unexpected=true;
        ++released;
    }
};

inline void samplerChecks() {
    using Spy=DispatchSpy;
    auto device=reinterpret_cast<VkDevice>(1);
    auto original=reinterpret_cast<VkSampler>(7);
    auto other=reinterpret_cast<VkSampler>(8);
    auto bank=std::make_unique<ttl::SamplerCache>();
    bank->start(device,Spy::create,Spy::destroy,32);
    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter=VK_FILTER_LINEAR;info.minFilter=VK_FILTER_NEAREST;
    info.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
    info.addressModeU=VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    info.addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    info.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.mipLodBias=-.5f;info.anisotropyEnable=true;info.maxAnisotropy=4;
    info.compareEnable=true;info.compareOp=VK_COMPARE_OP_GREATER;
    info.minLod=.25f;info.maxLod=3.f;info.borderColor=VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    bank->created(original,info);
    bank->created(original,info); // Two successful creates can return one handle.
    auto old=bank->stamp(original);
    CHECK(old && !Spy::made && !bank->stamp(other));
    VkSamplerReductionModeCreateInfo chain{VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO};
    info.pNext=&chain;
    bank->created(other,info);
    CHECK(!bank->stamp(other) && !bank->acquire(device,other,old));
    bank->removed(other);
    info={VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; // Original description is no longer live.
    auto first=bank->acquire(device,original,old);
    CHECK(first && Spy::made==1 && first==bank->acquire(device,original,old));
    const auto &copy=Spy::received;
    CHECK(copy.magFilter==VK_FILTER_LINEAR && copy.minFilter==VK_FILTER_NEAREST &&
          copy.mipmapMode==VK_SAMPLER_MIPMAP_MODE_LINEAR && copy.mipLodBias==-.5f &&
          copy.anisotropyEnable && copy.maxAnisotropy==4 && copy.compareEnable &&
          copy.compareOp==VK_COMPARE_OP_GREATER && copy.minLod==.25f && copy.maxLod==3 &&
          copy.borderColor==VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE &&
          copy.addressModeU==VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT &&
          copy.addressModeV==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER &&
          copy.addressModeW==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    bank->removed(original);
    CHECK(bank->stamp(original)==old);
    bank->reload();
    CHECK(first->get() && !Spy::released && first==bank->acquire(device,original,old));
    bank->removed(original);
    CHECK(!bank->stamp(original) && !bank->acquire(device,original,old));
    bank->created(original,info);
    const auto next=bank->stamp(original);
    CHECK(next && next!=old && !bank->acquire(device,original,old));
    Spy::fail=true;
    CHECK(!bank->acquire(device,original,next));
    Spy::fail=false;
    auto second=bank->acquire(device,original,next);
    CHECK(second && second!=first && Spy::made==2);
    first.reset();
    CHECK(Spy::released==1);
    second.reset();
    CHECK(Spy::released==1);
    bank->reload();
    CHECK(Spy::released==2 && bank->stamp(original)==next);
    auto late=bank->acquire(device,original,next);
    CHECK(late && Spy::made==3);
    bank->close();
    CHECK(!late->get() && Spy::released==3 && !bank->stamp(original));
    late.reset();
    CHECK(!Spy::unexpected && Spy::released==3);
    bank->start(device,Spy::create,Spy::destroy,1);
    bank->created(original,info);
    CHECK(bank->stamp(original)!=next && !bank->acquire(device,original,bank->stamp(original)));
    bank->close();
    std::cout<<"samplerLifecycle=ok created=3 released=3 unsupportedChain=refused\n";
}
}
