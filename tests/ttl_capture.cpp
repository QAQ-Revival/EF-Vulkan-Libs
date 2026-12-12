#include "ttl_capture_inputs.h"
#include "ttl_reuse.h"
#include "ttl_tile_replay.h"

namespace ttl_test {
struct Test {
    Device dev;
    Images images;
    Inputs inputs;
    VkRenderPass pass{};
    VkDescriptorPool pool{};
    VkFramebuffer targets[pairs]{};
    VkShaderModule vs{},ps{};
    VkDescriptorSetLayout sets[2]{};
    VkPipelineLayout layout{};
    std::unique_ptr<ef::ttl::Compositor> compositor;
    std::unique_ptr<ef::ttl::Capture> capture;
    ef::ttl::Capture tiled;
    ef::ttl::Layer layer;

    void setupCapture(const Code &code) {
        VK(layer.create(dev.d,vkGetDeviceProcAddr,dev.memory,extent));
        auto module=[&](auto &words,VkShaderModule &out) {
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize=words.size()*4;info.pCode=words.data();
            VK(vkCreateShaderModule(dev.d,&info,nullptr,&out));
        };
        module(code.vs,vs);module(code.lit,ps);
        VkDescriptorSetLayoutCreateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        VK(vkCreateDescriptorSetLayout(dev.d,&ds,nullptr,&sets[0]));
        VkDescriptorSetLayoutBinding extras[4]{};
        for (U i=0;i<4;++i) extras[i]={i,i?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                      1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        ds.bindingCount=4;ds.pBindings=extras;
        VK(vkCreateDescriptorSetLayout(dev.d,&ds,nullptr,&sets[1]));
        VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pi.setLayoutCount=2;pi.pSetLayouts=sets;
        VK(vkCreatePipelineLayout(dev.d,&pi,nullptr,&layout));
        const VkVertexInputBindingDescription vb{0,sizeof(Vertex),VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription attrs[]{
            {0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,0,VK_FORMAT_R32G32B32A32_SFLOAT,offsetof(Vertex,u)}
        };
        ef::ttl::CaptureRecipe recipe;
        recipe.vertex={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main"};
        recipe.lit={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,ps,"main"};
        recipe.input.vertexBindingDescriptionCount=1;recipe.input.pVertexBindingDescriptions=&vb;
        recipe.input.vertexAttributeDescriptionCount=2;recipe.input.pVertexAttributeDescriptions=attrs;
        recipe.front=VK_FRONT_FACE_CLOCKWISE;recipe.layout=layout;recipe.extras=sets[1];
        capture=std::make_unique<ef::ttl::Capture>();
        VK(capture->create(layer,recipe,code.opacity));
        CHECK(tiled.createTiled(layer,recipe,code.opacity,code.lit)==VK_ERROR_INITIALIZATION_FAILED);
        recipe.lit={};
        CHECK(tiled.createTiled(layer,recipe,code.opacity,code.vs)==VK_ERROR_FEATURE_NOT_PRESENT);
        VK(tiled.createTiled(layer,recipe,code.opacity,code.lit));
    }

    void setupOutput(const Code &code) {
        VkAttachmentDescription color{};
        color.format=Images::outputFormat;color.samples=VK_SAMPLE_COUNT_1_BIT;
        color.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout=color.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=1;rp.pAttachments=&color;rp.subpassCount=1;rp.pSubpasses=&sub;
        VK(vkCreateRenderPass(dev.d,&rp,nullptr,&pass));
        VK(ef::ttl::Compositor::create(compositor,dev.d,vkGetDeviceProcAddr,pass,0,code.composite));
        const VkDescriptorPoolSize sizes[]{
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,pairs*ef::ttl::descriptorsPerDraw+3*10},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,10}
        };
        VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        ci.maxSets=pairs+10;ci.poolSizeCount=2;ci.pPoolSizes=sizes;
        VK(vkCreateDescriptorPool(dev.d,&ci,nullptr,&pool));
        for (U i=0;i<pairs;++i) {
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass=pass;fb.width=extent.width;fb.height=extent.height;fb.layers=1;
            fb.attachmentCount=1;fb.pAttachments=&images.output.views[i];
            VK(vkCreateFramebuffer(dev.d,&fb,nullptr,&targets[i]));
        }
    }

    VkDescriptorSet litSet() const {
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&sets[1];
        VkDescriptorSet set{};
        VK(vkAllocateDescriptorSets(dev.d,&alloc,&set));
        const VkDescriptorImageInfo image{VK_NULL_HANDLE,images.colors.views[0],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=set;write.dstBinding=2;write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;write.pImageInfo=&image;
        vkUpdateDescriptorSets(dev.d,1,&write,0,nullptr);
        return set;
    }

    void record(bool mask) {
        const auto lit=mask?VK_NULL_HANDLE:litSet();
        auto cmd=dev.cmd;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cmd,&begin));
        inputs.upload(cmd);images.upload(cmd);
        const ef::ttl::Sample scene{images.depths.views.back(),Images::depthLayout};
        for (U i=0;i<pairs;++i) {
            auto draw=inputs.bind(cmd,images,i);
            if (i<3) draw.litExtras=lit;
            CHECK(capture->record(cmd,pool,layer,{})==VK_ERROR_INITIALIZATION_FAILED);
            VK(capture->record(cmd,pool,layer,draw));
            const auto pair=layer.samples();
            VkRenderPassBeginInfo output{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            output.renderPass=pass;output.framebuffer=targets[i];output.renderArea.extent=extent;
            vkCmdBeginRenderPass(cmd,&output,VK_SUBPASS_CONTENTS_INLINE);
            VK(compositor->record(cmd,pool,extent,{&pair,1},scene));
            vkCmdEndRenderPass(cmd);
        }
        images.download(cmd);
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(dev.queue,1,&submit,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(dev.queue));
        Data::verify(images.read(),mask);
    }
    void run(const Code &code) {
        inputs.create(dev);
        images.create(dev,Data::scene());
        setupCapture(code);
        setupOutput(code);
        record(true);
        VK(vkResetCommandPool(dev.d,dev.pool,0));
        VK(vkResetDescriptorPool(dev.d,pool,0));
        inputs.uniformOnly();
        record(false);
        checkReuse(*this);
        testTiles(*this);
    }
    ~Test() {
        if (!dev.d) return;
        auto d=dev.d;
        vkDeviceWaitIdle(d);
        capture.reset();compositor.reset();
        if (pool) vkDestroyDescriptorPool(d,pool,nullptr);
        if (layout) vkDestroyPipelineLayout(d,layout,nullptr);
        for (auto set:sets) if (set) vkDestroyDescriptorSetLayout(d,set,nullptr);
        for (auto fb:targets) if (fb) vkDestroyFramebuffer(d,fb,nullptr);
        if (pass) vkDestroyRenderPass(d,pass,nullptr);
        if (vs) vkDestroyShaderModule(d,vs,nullptr);
        if (ps) vkDestroyShaderModule(d,ps,nullptr);
    }
};
}

int main(int argc,char **argv) {
    using namespace ttl_test;
    try {
        Code code;
        code.compile();
        checkLimits();
        checkTilePolicy(code);
        if (argc==2 && std::string_view(argv[1])=="--cpu") return 0;
        if (argc!=2 || std::string_view(argv[1])!="--gpu") return 77;
        Diagnostics diagnostics;
        {
            Test test;
            test.dev.open(diagnostics);
            test.run(code);
        }
        std::cout<<"validationErrors="<<diagnostics.errors.load()<<" warnings="<<diagnostics.warnings.load()<<'\n';
        return diagnostics.errors || diagnostics.warnings?1:0;
    } catch (const std::exception &error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
