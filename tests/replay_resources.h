#pragma once
#include "replay_data.h"

namespace ttl_test {
inline std::vector<VkDescriptorSetLayoutBinding> layoutOf(U slot) {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    auto add=[&](U index,VkDescriptorType kind) {
        bindings.push_back({index,kind,1,VkShaderStageFlags(slot?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT),nullptr});
    };
    add(0,slot==2?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);
    if (slot==0) add(32,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC);
    if (slot==1) {
        add(1,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
        add(2,VK_DESCRIPTOR_TYPE_SAMPLER);
        add(3,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
        add(4,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        add(5,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    }
    if (slot==2) for (auto i:{1u,2u,3u}) add(i,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    return bindings;
}
struct Resources {
    VkDevice d{};
    Images images;
    VkBuffer data{};
    VkDeviceMemory memory{};
    VkDescriptorSetLayout shapes[3]{};
    std::shared_ptr<vk::PipelineLayout> layout;
    VkDescriptorPool pool{},gamePool{};
    VkDescriptorSet sets[5]{}; // VS, PS, replacing PS, narrow FX, wide FX.
    VkShaderModule vs{},ps{},lit[2]{};
    VkSampler samplers[2]{};
    VkRenderPass pass{},litPass{};
    VkFramebuffer targets[4]{};
    VkPipeline originals[2]{},effective[2]{};

    void init(const Device &dev,const ReplayCode &code,ttl::SamplerCache &cache) {
        d=dev.d;
        images.create(dev,ReplayData::upload());
        const ReplayData upload;
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=sizeof(upload);b.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|
                                      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        VK(vkCreateBuffer(d,&b,nullptr,&data));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,data,&req);
        memory=dev.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK(vkBindBufferMemory(d,data,memory,0));
        void *mapped{};
        VK(vkMapMemory(d,memory,0,b.size,0,&mapped));
        std::memcpy(mapped,&upload,sizeof(upload));
        vkUnmapMemory(d,memory);
        auto module=[&](auto &words,VkShaderModule &out) {
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize=words.size()*4;info.pCode=words.data();
            VK(vkCreateShaderModule(d,&info,nullptr,&out));
        };
        module(code.vertex,vs);module(code.original,ps);module(code.lit[0],lit[0]);module(code.lit[1],lit[1]);
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        VK(vkCreateSampler(d,&sampler,nullptr,&samplers[0]));
        cache.created(samplers[0],sampler);
        sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK(vkCreateSampler(d,&sampler,nullptr,&samplers[1]));
        cache.created(samplers[1],sampler);
        VkAttachmentDescription color{};
        color.format=Images::outputFormat;color.samples=VK_SAMPLE_COUNT_1_BIT;
        color.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout=color.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        const VkAttachmentReference ref[]={{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                           {VK_ATTACHMENT_UNUSED,VK_IMAGE_LAYOUT_UNDEFINED}};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=2;sub.pColorAttachments=ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=1;rp.pAttachments=&color;rp.subpassCount=1;rp.pSubpasses=&sub;
        VK(vkCreateRenderPass(d,&rp,nullptr,&litPass));
        sub.colorAttachmentCount=1;
        VK(vkCreateRenderPass(d,&rp,nullptr,&pass));
        for (U i=0;i<4;++i) {
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass=i<2?litPass:pass;fb.layers=1;fb.width=extent.width;fb.height=extent.height;
            fb.attachmentCount=1;fb.pAttachments=&images.output.views[i];
            VK(vkCreateFramebuffer(d,&fb,nullptr,&targets[i]));
        }
        VkDescriptorSetLayoutCreateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        for (U slot=0;slot<3;++slot) {
            const auto bindings=layoutOf(slot);
            ds.bindingCount=U(bindings.size());ds.pBindings=bindings.data();
            VK(vkCreateDescriptorSetLayout(d,&ds,nullptr,&shapes[slot]));
        }
        layout=std::make_shared<vk::PipelineLayout>();
        layout->d=d;layout->extras=2;
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=2;pl.pSetLayouts=shapes;
        VK(vkCreatePipelineLayout(d,&pl,nullptr,&layout->layout));
        pl.setLayoutCount=3;
        VK(vkCreatePipelineLayout(d,&pl,nullptr,&layout->extended));
        const VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,3},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,6},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,50},
            {VK_DESCRIPTOR_TYPE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC,1}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.poolSizeCount=U(std::size(sizes));pi.pPoolSizes=sizes;pi.maxSets=9;
        VK(vkCreateDescriptorPool(d,&pi,nullptr,&pool));
        VK(vkCreateDescriptorPool(d,&pi,nullptr,&gamePool));
    }

    void dropSources(ttl::SamplerCache &cache) {
        vkDestroyDescriptorPool(d,gamePool,nullptr);gamePool={};
        for (auto &source:samplers) {
            cache.removed(source);
            vkDestroySampler(d,source,nullptr);
            source={};
        }
    }

    void begin(VkCommandBuffer cmd,U target) const {
        VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        info.renderPass=target<2?litPass:pass;info.framebuffer=targets[target];info.renderArea.extent=extent;
        vkCmdBeginRenderPass(cmd,&info,VK_SUBPASS_CONTENTS_INLINE);
    }
    ~Resources() {
        if (!d) return;
        for (auto p:effective) if (p) vkDestroyPipeline(d,p,nullptr);
        for (auto p:originals) if (p) vkDestroyPipeline(d,p,nullptr);
        for (auto fb:targets) if (fb) vkDestroyFramebuffer(d,fb,nullptr);
        if (pass) vkDestroyRenderPass(d,pass,nullptr);
        if (litPass) vkDestroyRenderPass(d,litPass,nullptr);
        for (auto mod:{vs,ps,lit[0],lit[1]}) if (mod) vkDestroyShaderModule(d,mod,nullptr);
        if (pool) vkDestroyDescriptorPool(d,pool,nullptr);
        if (gamePool) vkDestroyDescriptorPool(d,gamePool,nullptr);
        for (auto sampler:samplers) if (sampler) vkDestroySampler(d,sampler,nullptr);
        for (auto shape:shapes) if (shape) vkDestroyDescriptorSetLayout(d,shape,nullptr);
        if (data) vkDestroyBuffer(d,data,nullptr);
        if (memory) vkFreeMemory(d,memory,nullptr);
    }
};

}
