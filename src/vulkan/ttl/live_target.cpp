#include "live_device.h"
#include "vulkan/runtime_state.h"

namespace ef::ttl {
struct LiveDevice::Surface {
    VkDevice device{};
    VkRenderPass pass{};
    std::shared_ptr<Compositor> compositor;
    ~Surface() {
        compositor.reset();
        if (pass) vk::api.DestroyRenderPass(device,pass,nullptr);
    }
    bool create(VkImageLayout layout,const Shaders &code) {
        auto &api=vk::api;
        device=vk::rt->device;
        VkAttachmentDescription colour{};
        colour.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        colour.samples=VK_SAMPLE_COUNT_1_BIT;
        colour.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        colour.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        colour.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colour.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colour.initialLayout=colour.finalLayout=layout;
        VkAttachmentReference dst{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=1;sub.pColorAttachments=&dst;

        // Import prior scene writes and return the colour to the layout
        // expected by the next game command. The copied depth is read only.
        constexpr auto stages=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        constexpr auto access=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;
        constexpr auto memory=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        const VkSubpassDependency dependencies[]{
            {VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,stages,memory,access,0},
            {0,VK_SUBPASS_EXTERNAL,stages,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,access,memory,0}};
        VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        info.attachmentCount=1;info.pAttachments=&colour;
        info.subpassCount=1;info.pSubpasses=&sub;
        info.dependencyCount=2;info.pDependencies=dependencies;
        if (api.CreateRenderPass(device,&info,nullptr,&pass)!=VK_SUCCESS) return false;
        std::unique_ptr<Compositor> output;
        if (Compositor::create(output,device,api.device,pass,0,code,vk::rt->graphicsCache.handle)!=VK_SUCCESS)
            return false;
        compositor=std::move(output);
        return true;
    }
};

namespace {
struct OutputFrame {
    std::shared_ptr<LiveDevice::Surface> surface;
    VkFramebuffer frame{};
    ~OutputFrame() {if (frame) vk::api.DestroyFramebuffer(surface->device,frame,nullptr);}
};
void enter(VkCommandBuffer cmd,const BatchTarget &target) noexcept {
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=target.pass;begin.framebuffer=target.framebuffer;begin.renderArea=target.area;
    vk::api.CmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
}
void leave(VkCommandBuffer cmd,const BatchTarget &) noexcept {vk::api.CmdEndRenderPass(cmd);}
}

bool LiveDevice::target(const Pending &p,BatchTarget &out) {
    auto &api=vk::api;
    if (p.colour.format!=26 || p.depth.format!=40 || !p.colour.extent(p.depth) ||
        !api.CreateFramebuffer || !api.DestroyFramebuffer || !api.CreateRenderPass || !api.DestroyRenderPass ||
        !api.CmdBeginRenderPass || !api.CmdEndRenderPass || !api.GetPhysicalDeviceFormatProperties) return false;
    auto &surface=surfaces[p.colourLayout];
    if (!surface) {
        VkFormatProperties properties{};
        api.GetPhysicalDeviceFormatProperties(vk::rt->physical,VK_FORMAT_B10G11R11_UFLOAT_PACK32,&properties);
        if (!(properties.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) return false;
        std::string error;
        if (composition.fragment.empty() && !composition.compile(error)) return false;
        auto result=std::make_shared<Surface>();
        if (!result->create(p.colourLayout,composition)) return false;
        surface=std::move(result);
    }
    auto lease=std::make_shared<OutputFrame>();
    lease->surface=surface;
    VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    info.renderPass=surface->pass;
    info.width=p.colour.width;info.height=p.colour.height;info.layers=1;
    info.attachmentCount=1;info.pAttachments=&p.colourView;
    if (api.CreateFramebuffer(surface->device,&info,nullptr,&lease->frame)!=VK_SUCCESS) return false;
    out.device=surface->device;out.pass=surface->pass;out.framebuffer=lease->frame;
    out.frame=p.frame;out.area={{0,0},{info.width,info.height}};out.samples=VK_SAMPLE_COUNT_1_BIT;
    out.color=p.colour;out.depth=p.depth;out.colorView=p.colourView;out.depthView={p.depthView,p.depthLayout};
    out.compositor=surface->compositor;out.lifetime=std::move(lease);
    out.enter=enter;out.leave=leave;
    return true;
}
} // namespace ef::ttl
