#pragma once
#include "replay_data.h"

namespace ttl_test {
struct Resources {
    VkDevice d{};
    Images images;
    VkBuffer data{};
    VkDeviceMemory memory{};
    VkDescriptorSetLayout shapes[3]{};
    std::shared_ptr<vk::PipelineLayout> layout;
    VkDescriptorPool pool{};
    VkDescriptorSet sets[5]{}; // VS, PS, replacing PS, narrow FX, wide FX.
    VkShaderModule vs{},ps{},lit{};
    VkRenderPass pass{};
    VkFramebuffer targets[4]{};
    VkPipeline originals[2]{},effective[2]{};

    void init(const Device &dev,const ReplayCode &code) {
        d=dev.d;
        images.create(dev,ReplayData::upload());
        const ReplayData upload;
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=sizeof(upload);b.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|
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
        module(code.vertex,vs);module(code.original,ps);module(code.lit,lit);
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
        VK(vkCreateRenderPass(d,&rp,nullptr,&pass));
        for (U i=0;i<4;++i) {
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass=pass;fb.layers=1;fb.width=extent.width;fb.height=extent.height;
            fb.attachmentCount=1;fb.pAttachments=&images.output.views[i];
            VK(vkCreateFramebuffer(d,&fb,nullptr,&targets[i]));
        }
        VkDescriptorSetLayoutCreateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        for (U slot=0;slot<3;++slot) {
            VkDescriptorSetLayoutBinding bindings[4]{};
            ds.bindingCount=slot==2?4:1;
            for (U i=0;i<ds.bindingCount;++i) {
                bindings[i].binding=i;bindings[i].descriptorCount=1;
                bindings[i].descriptorType=slot<2?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
                    i?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                bindings[i].stageFlags=slot?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
            }
            ds.pBindings=bindings;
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
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,4},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,46}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.poolSizeCount=3;pi.pPoolSizes=sizes;pi.maxSets=9;
        VK(vkCreateDescriptorPool(d,&pi,nullptr,&pool));
    }

    void begin(VkCommandBuffer cmd,U target) const {
        VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        info.renderPass=pass;info.framebuffer=targets[target];info.renderArea.extent=extent;
        vkCmdBeginRenderPass(cmd,&info,VK_SUBPASS_CONTENTS_INLINE);
    }
    ~Resources() {
        if (!d) return;
        for (auto p:effective) if (p) vkDestroyPipeline(d,p,nullptr);
        for (auto p:originals) if (p) vkDestroyPipeline(d,p,nullptr);
        for (auto fb:targets) if (fb) vkDestroyFramebuffer(d,fb,nullptr);
        if (pass) vkDestroyRenderPass(d,pass,nullptr);
        for (auto mod:{vs,ps,lit}) if (mod) vkDestroyShaderModule(d,mod,nullptr);
        if (pool) vkDestroyDescriptorPool(d,pool,nullptr);
        for (auto shape:shapes) if (shape) vkDestroyDescriptorSetLayout(d,shape,nullptr);
        if (data) vkDestroyBuffer(d,data,nullptr);
        if (memory) vkFreeMemory(d,memory,nullptr);
    }
};

// Publish the evidence at descriptor creation, not by reverse-looking up a
// Vulkan handle after its originating game bind has been replaced.
inline ttl::ReplayResources provision(const Device &dev,const std::shared_ptr<Resources> &resources) {
    auto &r=*resources;
    ttl::ReplayResources ledger;
    ledger.cmd=dev.cmd;ledger.pool=r.pool;ledger.poolOwner=resources;ledger.screen=extent;
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(dev.gpu,&props);
    ledger.uniformAlignment=props.limits.minUniformBufferOffsetAlignment;
    ledger.buffers[r.data]={sizeof(ReplayData),resources};
    ledger.opacity[{r.data,7*256}]={1,0,0,2};
    ledger.opacity[{r.data,8*256}]={.5f,0,0,2};
    for (auto image:r.images.colors.views) ledger.images.emplace(image,resources);
    for (U i=0;i<5;++i) {
        U slot=i==0?0:i<3?1:2;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=r.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&r.shapes[slot];
        VK(vkAllocateDescriptorSets(r.d,&ai,&r.sets[i]));
        auto &set=ledger.sets[r.sets[i]];
        set.layout=r.layout->extended;set.slot=slot;set.owner=resources;
        VkDescriptorBufferInfo buffer{r.data,i<2?0ull:i==2?1024ull:(i+2)*256ull,16};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=r.sets[i];write.descriptorCount=1;write.pBufferInfo=&buffer;
        write.descriptorType=i<3?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        vkUpdateDescriptorSets(r.d,1,&write,0,nullptr);
        set.bindings[0]={write.descriptorType,buffer};
        if (i<3) continue;
        for (U b:{1u,2u}) {
            auto view=r.images.colors.views[b==1?2:i-3];
            const VkDescriptorImageInfo img{VK_NULL_HANDLE,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            write.dstBinding=b;write.pBufferInfo=nullptr;write.pImageInfo=&img;
            write.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            vkUpdateDescriptorSets(r.d,1,&write,0,nullptr);
            set.bindings[b]={write.descriptorType,{},ttl::Sample{view}};
        }
    }
    return ledger;
}
}
