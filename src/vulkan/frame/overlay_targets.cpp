#include "overlay_targets.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
VkRenderPass make_pass(VkFormat format,bool clear) {
    VkAttachmentDescription color{};
    color.format=format;color.samples=VK_SAMPLE_COUNT_1_BIT;
    color.loadOp=clear?VK_ATTACHMENT_LOAD_OP_CLEAR:VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout=clear?VK_IMAGE_LAYOUT_UNDEFINED:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    color.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount=1;subpass.pColorAttachments=&ref;
    constexpr auto samples=VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr auto writes=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto access=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    // A later pass can sample a completed layer, then append to it again.
    VkSubpassDependency deps[]{
        {VK_SUBPASS_EXTERNAL,0,samples|writes,writes,VK_ACCESS_SHADER_READ_BIT|access,access},
        {0,VK_SUBPASS_EXTERNAL,writes,samples|writes,access,VK_ACCESS_SHADER_READ_BIT|access}
    };
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount=1;rp.pAttachments=&color;
    rp.subpassCount=1;rp.pSubpasses=&subpass;
    rp.dependencyCount=2;rp.pDependencies=deps;
    VkRenderPass pass{};
    return api.CreateRenderPass(rt->device,&rp,nullptr,&pass)==VK_SUCCESS?pass:nullptr;
}
}
OverlayLayer::~OverlayLayer() {
    if (framebuffer) api.DestroyFramebuffer(color.device,framebuffer,nullptr);
    if (load) api.DestroyRenderPass(color.device,load,nullptr);
    if (clear) api.DestroyRenderPass(color.device,clear,nullptr);
}

bool OverlayLayer::create(const View &target,uint64_t remaining) {
    const auto device=rt->device;
    const auto fmt=image_format(target.viewFormat);
    const auto w=target.data->width,h=target.data->height;
    if (!fmt || !w || !h || w>16384 || h>16384 || image_bytes(fmt,w,h)>remaining ||
        !api.GetImageMemoryRequirements || !api.BindImageMemory || !api.GetPhysicalDeviceFormatProperties) return false;
    VkFormatProperties properties{};
    api.GetPhysicalDeviceFormatProperties(rt->physical,fmt,&properties);
    constexpr auto needs=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((properties.optimalTilingFeatures&needs)!=needs) return false;
    color.device=device;color.width=w;color.height=h;color.format=fmt;
    color.destroy=api.DestroyImage;color.destroyView=api.DestroyImageView;color.freeMemory=api.FreeMemory;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType=VK_IMAGE_TYPE_2D;ci.extent={w,h,1};ci.format=fmt;
    ci.arrayLayers=ci.mipLevels=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
    ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkImage image{};
    if (api.CreateImage(device,&ci,nullptr,&image)!=VK_SUCCESS) return false;
    color.image=image;
    VkMemoryRequirements req{};
    api.GetImageMemoryRequirements(device,image,&req);
    if (req.size>remaining) return false;
    const auto &mem=rt->memory;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize=req.size;
    for (uint32_t i=0;i<mem.memoryTypeCount;++i) {
        if (!(req.memoryTypeBits&(1u<<i)) || !(mem.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
        alloc.memoryTypeIndex=i;
        VkDeviceMemory memory{};
        if (api.AllocateMemory(device,&alloc,nullptr,&memory)==VK_SUCCESS) {color.memory=memory;break;}
    }
    if (!color.memory || api.BindImageMemory(device,image,color.memory,0)!=VK_SUCCESS) return false;
    color.allocation=req.size;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=fmt;
    vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageView view{};
    if (api.CreateImageView(device,&vi,nullptr,&view)!=VK_SUCCESS) return false;
    color.view=view;
    clear=make_pass(fmt,true);load=make_pass(fmt,false);
    if (!clear || !load) return false;
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass=clear;fi.attachmentCount=1;fi.pAttachments=&color.view;
    fi.width=w;fi.height=h;fi.layers=1;
    VkFramebuffer fb{};
    if (api.CreateFramebuffer(device,&fi,nullptr,&fb)!=VK_SUCCESS) return false;
    framebuffer=fb;
    return true;
}

const OverlayTargets::Binding *OverlayTargets::find(const Data *key) const {
    auto found=bindings.find(key);
    return found==bindings.end()?nullptr:&found->second;
}

void OverlayTargets::prepare(const std::vector<OverlayItem> &items) {
    bindings.clear();
    std::array<const View *,8> outputs{};
    size_t count=0;
    for (const auto &item:items) if (item.target.data &&
        bindings.try_emplace(item.target.data.get()).second && count<outputs.size())
        outputs[count++]=&item.target;
    // The caller has waited for this slot and reset its command pool.
    // Release displaced images before allocating replacements.
    pool.resize(count);
    uint64_t remaining=96ull<<20;
    for (size_t i=0;i<count;++i) {
        auto &layer=pool[i];
        const auto &target=*outputs[i];
        if (layer && (layer.use_count()>1 || layer->color.width!=target.data->width || layer->color.height!=target.data->height ||
                      layer->color.format!=image_format(target.viewFormat))) layer.reset();
        if (layer) remaining-=layer->color.allocation;
    }
    for (size_t i=0;i<count;++i) {
        const auto &target=*outputs[i];
        auto &layer=pool[i];
        if (!layer) {
            auto fresh=std::make_shared<OverlayLayer>();
            if (!fresh->create(target,remaining)) continue;
            remaining-=fresh->color.allocation;
            layer=std::move(fresh);
        }
        layer->ready=false;
        bindings.at(target.data.get()).layer=layer.get();
    }
}

// Draw bindings in the game use GENERAL. Publish the complete batch
// only after all its writers succeeded, including inter-layer samples.
bool OverlayTargets::publish(VkCommandBuffer cmd) const {
    if (!api.CmdPipelineBarrier || pool.empty() || pool.size()!=bindings.size() || pool.size()>8) return false;
    std::array<VkImageMemoryBarrier,8> images{};
    u32 n=0;
    for (const auto &layer:pool) {
        if (!layer || !layer->ready) return false;
        auto &b=images[n++];
        b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;
        b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT;
        b.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;b.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        b.image=layer->color.image;
        b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    }
    api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           0,0,nullptr,0,nullptr,n,images.data());
    return true;
}
} // namespace ef::vk
