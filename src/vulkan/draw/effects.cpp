#include "vulkan/runtime_state.h"
#include "vulkan/resources/images.h"
#include "packet.h"
#include "variants.h"
#include <cstring>

namespace ef::vk {
namespace {
bool bind_effect(VkCommandBuffer cmd,GraphicsPipeline &layout,GraphicsPipeline::Variant &effect,const ef::Packet &packet,
                 BatchDraw &draw,bool rain) {
    const auto pipeline=effect_pipeline(layout,effect,draw.wide,rain);
    if (!pipeline) return false;
    auto d=rt->device;
    auto &recording=rt->recordings[cmd];
    std::array<std::shared_ptr<ef::Texture>,3> textures;
    std::array<VkImageView,3> views{};
    const bool legacy=effect.mode==FragmentMode::Script;
    // A cutout-only shader uses binding 2 directly. Avoid allocating a
    // parameter buffer or a dummy emission texture for depth passes.
    const bool uniform=legacy || effect.mode==FragmentMode::Glow || effect.mode==FragmentMode::MaskedGlow;
    const bool mask=legacy || effect.mode==FragmentMode::Cutout || effect.mode==FragmentMode::MaskedGlow;
    const bool used[]={uniform,uniform,mask,rain};
    for (u32 i=0;i<views.size();++i) {
        if (!used[i+1]) continue;
        const auto &view=legacy?packet.slots.get(ef::DrawSlots::PixelViews,60+i):
            i==2?packet.rainSample:i==1?packet.cutout:packet.glow?packet.glow->texture:rt->transparent;
        textures[i]=rt->kernels.image(view.data?view:(i?rt->opaque:rt->transparent));
        if (!textures[i] || !(views[i]=textures[i]->sampled(view.viewFormat))) return false;
    }
    const auto shift=packet.glow?packet.glow->shift:std::array<float,4>{};
    auto &last=recording.effects;
    if (last.set && last.views==views && (legacy?
        last.params && !memcmp(last.params->data(),packet.params->data(),sizeof(*packet.params)):
        !last.params && last.shift==shift)) {
        draw.extra=last.set;
        draw.pipeline=pipeline;
        ++rt->metrics.effectsReused;
        return true;
    }
    auto &bank=recording.setPools[rt->fxLayout];
    if (!bank.remaining) {
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,32},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,96}};
        VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.maxSets=32;info.poolSizeCount=2;info.pPoolSizes=sizes;
        if (api.CreateDescriptorPool(d,&info,nullptr,&bank.pool)!=VK_SUCCESS) return false;
        recording.descriptors.push_back(bank.pool);
        bank.remaining=32;
    }
    VkDescriptorBufferInfo buffer{};
    if (uniform) {
        const auto params=legacy?std::span<const float>(*packet.params):std::span<const float>(shift);
        auto data=stream(cmd,{reinterpret_cast<const unsigned char *>(params.data()),params.size_bytes()});
        if (!data.buffer) return false;
        buffer={data.buffer,data.offset,params.size_bytes()};
    }
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool=bank.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&rt->fxLayout;
    VkDescriptorSet set{};
    if (api.AllocateDescriptorSets(d,&ai,&set)!=VK_SUCCESS) return false;
    --bank.remaining;
    VkDescriptorImageInfo images[3]{};
    VkWriteDescriptorSet writes[4]{};
    u32 count=0;
    for (u32 i=0;i<std::size(used);++i) {
        if (!used[i]) continue;
        auto &w=writes[count++];
        w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet=set;w.dstBinding=i;w.descriptorCount=1;
        w.descriptorType=i?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if (i) {
            recording.pins.push_back(std::move(textures[i-1]));
            images[i-1]={nullptr,views[i-1],VK_IMAGE_LAYOUT_GENERAL};
            w.pImageInfo=&images[i-1];
        } else w.pBufferInfo=&buffer;
    }
    api.UpdateDescriptorSets(d,count,writes,0,nullptr);
    draw.extra=set;
    draw.pipeline=pipeline;
    last={packet.params,shift,views,set};
    ++rt->metrics.effectsBuilt;
    return true;
}
}

void prepare_fx(VkCommandBuffer cmd,GraphicsPipeline &layout,const ef::Packet &packet,BatchDraw &draw) {
    const bool rain=bool(packet.rainSample.data);
    auto &effect=layout.effect(bool(packet.glow),bool(packet.cutout.data),rain);
    bool bound=bind_effect(cmd,layout,effect,packet,draw,rain);
    if (rain) {
        if (bound) ++rt->metrics.rainSamples;
        else {
            ++rt->metrics.unavailableRain;
            if (packet.glow || packet.cutout.data) bound=bind_effect(cmd,layout,effect,packet,draw,false);
        }
    }
    if (packet.cutout.data) {
        if (bound) ++rt->metrics.cutouts;
        else {
            ++rt->metrics.unavailableCutouts;
            if (packet.glow) bound=bind_effect(cmd,layout,layout.glow,packet,draw,false);
        }
    }
    if (packet.glow) {
        if (bound && effect.mode!=FragmentMode::Cutout) ++rt->metrics.emissions;
        else ++rt->metrics.unavailableGlow;
    }
}
} // namespace ef::vk
