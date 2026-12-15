#include "capture_internal.h"

namespace ef::ttl {
namespace {
constexpr auto colorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr auto depthFormat=VK_FORMAT_D32_SFLOAT;
constexpr auto colorRead=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto depthRead=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
}

Layer::Layer()=default;
Layer::~Layer()=default;

Layer::State::~State() {
    if (!api) return;
    auto d=api->d;
    for (auto fb:targets) if (fb) api->DestroyFramebuffer(d,fb,nullptr);
    if (keep) api->DestroyRenderPass(d,keep,nullptr);
    if (pass) api->DestroyRenderPass(d,pass,nullptr);
    for (auto img:{&color,&depth}) {
        for (auto view:img->view) if (view) api->DestroyImageView(d,view,nullptr);
        if (img->image) api->DestroyImage(d,img->image,nullptr);
        if (img->memory) api->FreeMemory(d,img->memory,nullptr);
    }
}

VkResult Layer::State::renderPass(bool preserve) {
    VkAttachmentDescription attachments[2]{};
    for (auto &a:attachments) {
        a.samples=VK_SAMPLE_COUNT_1_BIT;
        a.loadOp=preserve?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    }
    attachments[0].format=colorFormat;attachments[0].finalLayout=colorRead;
    attachments[1].format=depthFormat;attachments[1].finalLayout=depthRead;
    if (preserve) for (auto &a:attachments) a.initialLayout=a.finalLayout;
    // A forward-lit shader can write an auxiliary target. Explicitly discard
    // that slot in this subpass without allocating another colour image.
    const VkAttachmentReference colors[]{
        {0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},{VK_ATTACHMENT_UNUSED,VK_IMAGE_LAYOUT_UNDEFINED}
    };
    VkAttachmentReference z{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount=2;sub.pColorAttachments=colors;sub.pDepthStencilAttachment=&z;
    constexpr VkPipelineStageFlags writes=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags modify=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    constexpr VkAccessFlags read=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    // Use identical dependencies in both compatible passes. Order previous
    // stores and compositor samples before reloading both attachments.
    const VkSubpassDependency deps[]={
        {VK_SUBPASS_EXTERNAL,0,writes|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,writes,
            modify|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT,modify|read,0},
        {0,VK_SUBPASS_EXTERNAL,writes,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
            modify,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT,0}
    };
    VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount=2;info.pAttachments=attachments;info.subpassCount=1;info.pSubpasses=&sub;
    info.dependencyCount=2;info.pDependencies=deps;
    VkRenderPass handle{};
    auto rc=api->CreateRenderPass(api->d,&info,nullptr,&handle);
    if (rc==VK_SUCCESS) (preserve?keep:pass)=handle;
    return rc;
}

VkResult Layer::State::allocate(Image &out,const VkPhysicalDeviceMemoryProperties &memory,bool z) {
    const auto d=api->d;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType=VK_IMAGE_TYPE_2D;info.format=z?depthFormat:colorFormat;
    info.extent={extent.width,extent.height,1};info.mipLevels=1;info.arrayLayers=2;
    info.samples=VK_SAMPLE_COUNT_1_BIT;info.tiling=VK_IMAGE_TILING_OPTIMAL;
    info.usage=VK_IMAGE_USAGE_SAMPLED_BIT|transfer|
        (z?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    VkImage image{};
    auto rc=api->CreateImage(d,&info,nullptr,&image);
    if (rc!=VK_SUCCESS) return rc;
    out.image=image;
    VkMemoryRequirements req{};
    api->GetImageMemoryRequirements(d,image,&req);
    if (req.size>limit-bytes) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize=req.size;
    for (;alloc.memoryTypeIndex<memory.memoryTypeCount;++alloc.memoryTypeIndex)
        if ((req.memoryTypeBits&(1u<<alloc.memoryTypeIndex)) &&
            (memory.memoryTypes[alloc.memoryTypeIndex].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
    if (alloc.memoryTypeIndex==memory.memoryTypeCount) return VK_ERROR_FEATURE_NOT_PRESENT;
    VkDeviceMemory mem{};
    rc=api->AllocateMemory(d,&alloc,nullptr,&mem);
    if (rc!=VK_SUCCESS) return rc;
    out.memory=mem;
    bytes+=req.size;
    rc=api->BindImageMemory(d,image,mem,0);
    if (rc!=VK_SUCCESS) return rc;
    for (std::uint32_t i=0;i<2;++i) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image=image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=info.format;
        view.subresourceRange={VkImageAspectFlags(z?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT),0,1,i,1};
        VkImageView handle{};
        rc=api->CreateImageView(d,&view,nullptr,&handle);
        if (rc!=VK_SUCCESS) return rc;
        out.view[i]=handle;
    }
    return VK_SUCCESS;
}

VkResult Layer::create(VkDevice device,PFN_vkGetDeviceProcAddr get,
                       const VkPhysicalDeviceMemoryProperties &memory,VkExtent2D extent,VkDeviceSize maxBytes) {
    return storage(device,get,memory,extent,maxBytes,0);
}

VkResult Layer::storage(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceMemoryProperties &memory,
                        VkExtent2D extent,VkDeviceSize maxBytes,VkImageUsageFlags transfer) {
    if (state || !device || !get || !extent.width || !extent.height) return VK_ERROR_INITIALIZATION_FAILED;
    auto s=std::make_unique<State>();
    s->api=std::make_shared<CaptureDevice>();
    if (!s->api->load(device,get)) return VK_ERROR_INITIALIZATION_FAILED;
    s->extent=extent;
    s->limit=maxBytes;
    s->transfer=transfer;
    auto rc=s->allocate(s->color,memory,false);
    if (rc!=VK_SUCCESS) return rc;
    rc=s->allocate(s->depth,memory,true);
    if (rc!=VK_SUCCESS) return rc;
    if (transfer==VK_IMAGE_USAGE_TRANSFER_DST_BIT) {state=std::move(s);return VK_SUCCESS;}
    rc=s->renderPass(false);
    if (rc!=VK_SUCCESS) return rc;
    for (unsigned i=0;i<2;++i) {
        const VkImageView views[]{s->color.view[i],s->depth.view[i]};
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass=s->pass;fb.attachmentCount=2;fb.pAttachments=views;
        fb.width=extent.width;fb.height=extent.height;fb.layers=1;
        VkFramebuffer handle{};
        rc=s->api->CreateFramebuffer(device,&fb,nullptr,&handle);
        if (rc!=VK_SUCCESS) return rc;
        s->targets[i]=handle;
    }
    state=std::move(s);
    return VK_SUCCESS;
}

VkDeviceSize Layer::bytes() const {return state?state->bytes:0;}

VkResult Layer::prepareLoad() {
    if (!state) return VK_ERROR_INITIALIZATION_FAILED;
    return state->keep?VK_SUCCESS:state->renderPass(true);
}

void Layer::releaseLoad() noexcept {
    if (state->keep) state->api->DestroyRenderPass(state->api->d,state->keep,nullptr);
    state->keep={};
}

bool Layer::complete(VkDevice device,VkExtent2D extent,bool archive,bool load) const noexcept {
    if (!state || !state->api || state->api->d!=device ||
        state->extent.width!=extent.width || state->extent.height!=extent.height) return false;
    for (auto image:{&state->color,&state->depth})
        if (!image->memory || !image->image || !image->view[0] || !image->view[1] ||
            image->view[0]==image->view[1]) return false;
    if (archive) return state->transfer==VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return state->pass && state->targets[0] && state->targets[1] && (!load || state->keep);
}

Pair Layer::samples() const {
    if (!state) return {};
    auto face=[&](unsigned i) -> Face {
        return {{state->color.view[i],colorRead},{state->depth.view[i],depthRead}};
    };
    return {face(0),face(1)};
}
}
