// Headless pixel test. No runtime loader, swapchain, game files or device hooks.
#include "vulkan/ttl/compositor.h"
#include "ttl_images.h"


namespace ttl_test {
using ef::ttl::Compositor;
using ef::ttl::Pair;
using ef::ttl::Sample;

struct Case {
    Device device;
    Images images;
    VkRenderPass pass{};
    VkDescriptorPool pool{};
    VkFramebuffer targets[pairs]{};
    std::unique_ptr<Compositor> compositor;

    void setup(const ef::ttl::Shaders &shaders) {
        const auto d=device.d;
        VkAttachmentDescription color{};
        color.format=Images::outputFormat;color.samples=VK_SAMPLE_COUNT_1_BIT;
        color.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout=color.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount=1;subpass.pColorAttachments=&ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=1;rp.pAttachments=&color;rp.subpassCount=1;rp.pSubpasses=&subpass;
        VK(vkCreateRenderPass(d,&rp,nullptr,&pass));
        VK(Compositor::create(compositor,d,vkGetDeviceProcAddr,pass,0,shaders));
        VkDescriptorPoolSize slots{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,pairs*ef::ttl::descriptorsPerDraw};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.poolSizeCount=1;pi.pPoolSizes=&slots;pi.maxSets=pairs;
        VK(vkCreateDescriptorPool(d,&pi,nullptr,&pool));
        for (U i=0;i<pairs;++i) {
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass=pass;fb.layers=1;fb.width=extent.width;fb.height=extent.height;
            fb.attachmentCount=1;fb.pAttachments=&images.output.views[i];
            VK(vkCreateFramebuffer(d,&fb,nullptr,&targets[i]));
        }
    }

    void submit() {
        const auto cmd=device.cmd;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cmd,&begin));
        images.upload(cmd);
        auto face=[&](U i) {
            return ef::ttl::Face{{images.colors.views[i]},{images.depths.views[i],Images::depthLayout}};
        };
        std::array<Pair,pairs+1> layers{};
        for (U i=0;i<pairs;++i) layers[i]={face(2*i),face(2*i+1)};
        const Sample scene{images.depths.views.back(),Images::depthLayout};
        const auto all=std::span<const Pair>(layers);
        CHECK(compositor->record(cmd,pool,extent,{},scene)==VK_ERROR_INITIALIZATION_FAILED);
        CHECK(compositor->record(cmd,pool,extent,all,scene)==VK_ERROR_INITIALIZATION_FAILED);
        CHECK(compositor->record(cmd,pool,extent,all.last(1),scene)==VK_ERROR_INITIALIZATION_FAILED);
        CHECK(compositor->record(cmd,pool,extent,all.first(1),{})==VK_ERROR_INITIALIZATION_FAILED);
        CHECK(compositor->record(cmd,pool,{},all.first(1),scene)==VK_ERROR_INITIALIZATION_FAILED);
        Sample invalid{scene.view,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
        CHECK(compositor->record(cmd,pool,extent,all.first(1),invalid)==VK_ERROR_INITIALIZATION_FAILED);
        for (U i=0;i<pairs;++i) {
            VkRenderPassBeginInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            passInfo.renderPass=pass;passInfo.framebuffer=targets[i];passInfo.renderArea.extent=extent;
            vkCmdBeginRenderPass(cmd,&passInfo,VK_SUBPASS_CONTENTS_INLINE);
            VK(compositor->record(cmd,pool,extent,all.first(i+1),scene));
            vkCmdEndRenderPass(cmd);
        }
        images.download(cmd);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submission.commandBufferCount=1;submission.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(device.queue,1,&submission,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(device.queue));
    }

    ~Case() {
        if (!device.d) return;
        vkDeviceWaitIdle(device.d);
        compositor.reset();
        for (auto fb:targets) if (fb) vkDestroyFramebuffer(device.d,fb,nullptr);
        if (pass) vkDestroyRenderPass(device.d,pass,nullptr);
        if (pool) vkDestroyDescriptorPool(device.d,pool,nullptr);
    }
};
}

int main() {
    using namespace ttl_test;
    try {
        ef::ttl::Shaders shaders;
        std::string error;
        CHECK(shaders.compile(error));
        Diagnostics diagnostics;
        {
            Case test;
            const Fixture fixture;
            test.device.open(diagnostics);
            test.images.create(test.device,fixture.upload);
            test.setup(shaders);
            test.submit();
            fixture.verify(test.images.read());
        }
        std::cout<<"khronosValidation=on syncValidation=on errors="<<diagnostics.errors.load()
                 <<" warnings="<<diagnostics.warnings.load()<<'\n';
        return diagnostics.errors || diagnostics.warnings ? 1 : 0;
    } catch (const std::exception &error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
