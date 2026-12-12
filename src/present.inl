// Present UI work on the same queue that the application uses. Each image
// owns its semaphore, recording, and pinned textures until reacquisition.
void VKAPI_CALL onGetDeviceQueue(VkDevice d,u32 family,u32 index,VkQueue *q) {
    api.GetDeviceQueue(d,family,index,q);
    if (d==active.load() && *q) {
        std::unique_lock lock(rt->guard);
        rt->queues[*q]=family;
    }
}
void VKAPI_CALL onGetDeviceQueue2(VkDevice d,const VkDeviceQueueInfo2 *info,VkQueue *q) {
    api.GetDeviceQueue2(d,info,q);
    if (d==active.load() && *q) {
        std::unique_lock lock(rt->guard);
        rt->queues[*q]=info->queueFamilyIndex;
    }
}
VkResult VKAPI_CALL onCreateSwapchainKHR(VkDevice d,const VkSwapchainCreateInfoKHR *ci,const VkAllocationCallbacks *a,VkSwapchainKHR *out) {
    auto result=api.CreateSwapchainKHR(d,ci,a,out);
    if (result==VK_SUCCESS && d==active.load() && (ci->imageUsage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
        && ci->imageArrayLayers==1) {
        std::unique_lock lock(rt->guard);
        auto &surface=rt->surfaces[*out];
        surface.format=ci->imageFormat;
        surface.extent=ci->imageExtent;
        rt->windowW=ci->imageExtent.width;rt->windowH=ci->imageExtent.height;
        rt->log<<"Vulkan target "<<rt->windowW<<"x"<<rt->windowH<<" format="<<ci->imageFormat<<std::endl;
    }
    return result;
}
void close_surface(Surface &sc) {
    auto d=rt->device;
    for (auto &slot:sc.slots) {
        if (slot.submitted) api.WaitForFences(d,1,&slot.complete,VK_TRUE,UINT64_MAX);
        if (slot.pool) api.DestroyCommandPool(d,slot.pool,nullptr);
        if (slot.descriptorPool) api.DestroyDescriptorPool(d,slot.descriptorPool,nullptr);
        if (slot.command) reset_recording(slot.command,true);
        if (slot.ready) api.DestroySemaphore(d,slot.ready,nullptr);
        if (slot.complete) api.DestroyFence(d,slot.complete,nullptr);
        if (slot.framebuffer) api.DestroyFramebuffer(d,slot.framebuffer,nullptr);
        if (slot.view) api.DestroyImageView(d,slot.view,nullptr);
    }
    for (auto &[_,p]:sc.pipelines) if (p) api.DestroyPipeline(d,p,nullptr);
    if (sc.layout) api.DestroyPipelineLayout(d,sc.layout,nullptr);
    if (sc.descriptors) api.DestroyDescriptorSetLayout(d,sc.descriptors,nullptr);
    if (sc.sampler) api.DestroySampler(d,sc.sampler,nullptr);
    if (sc.pass) api.DestroyRenderPass(d,sc.pass,nullptr);
}
void VKAPI_CALL onDestroySwapchainKHR(VkDevice d,VkSwapchainKHR chain,const VkAllocationCallbacks *a) {
    if (active.load()==d) {
        std::unique_lock lock(rt->guard);
        auto it=rt->surfaces.find(chain);
        if (it!=rt->surfaces.end()) {
            close_surface(it->second);
            rt->surfaces.erase(it);
        }
    }
    api.DestroySwapchainKHR(d,chain,a);
}

bool make_surface(VkSwapchainKHR chain,Surface &sc,u32 family) {
    auto d=rt->device;
    sc.family=family;
    u32 n=0;
    if (api.GetSwapchainImagesKHR(d,chain,&n,nullptr)!=VK_SUCCESS || !n) return false;
    std::vector<VkImage> images(n);
    if (api.GetSwapchainImagesKHR(d,chain,&n,images.data())!=VK_SUCCESS) return false;
    VkAttachmentDescription color{};
    color.format=sc.format;color.samples=VK_SAMPLE_COUNT_1_BIT;
    color.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout=color.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount=1;subpass.pColorAttachments=&ref;
    VkSubpassDependency dep{};
    dep.srcSubpass=VK_SUBPASS_EXTERNAL;dep.dstSubpass=0;
    dep.srcStageMask=dep.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount=1;rp.pAttachments=&color;rp.subpassCount=1;rp.pSubpasses=&subpass;rp.dependencyCount=1;rp.pDependencies=&dep;
    if (api.CreateRenderPass(d,&rp,nullptr,&sc.pass)!=VK_SUCCESS) return false;
    const VkDescriptorSetLayoutBinding bindings[]={
        {15,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT},
        {132,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT},
        {224,VK_DESCRIPTOR_TYPE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT}
    };
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    di.bindingCount=3;di.pBindings=bindings;
    if (api.CreateDescriptorSetLayout(d,&di,nullptr,&sc.descriptors)!=VK_SUCCESS) return false;
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount=1;pi.pSetLayouts=&sc.descriptors;
    if (api.CreatePipelineLayout(d,&pi,nullptr,&sc.layout)!=VK_SUCCESS) return false;
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter=sampler.minFilter=VK_FILTER_LINEAR;
    sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;sampler.maxLod=VK_LOD_CLAMP_NONE;
    sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (api.CreateSampler(d,&sampler,nullptr,&sc.sampler)!=VK_SUCCESS) return false;
    sc.slots.resize(n);
    for(u32 i=0;i<n;++i) {
        auto &slot=sc.slots[i];slot.image=images[i];
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=slot.image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=sc.format;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        if(api.CreateImageView(d,&vi,nullptr,&slot.view)!=VK_SUCCESS) return false;
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.attachmentCount=1;fi.pAttachments=&slot.view;fi.renderPass=sc.pass;
        fi.width=sc.extent.width;fi.height=sc.extent.height;fi.layers=1;
        if(api.CreateFramebuffer(d,&fi,nullptr,&slot.framebuffer)!=VK_SUCCESS) return false;
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.queueFamilyIndex=family;
        if (api.CreateCommandPool(d,&pool,nullptr,&slot.pool)!=VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=slot.pool;ai.commandBufferCount=1;
        if (api.AllocateCommandBuffers(d,&ai,&slot.command)!=VK_SUCCESS) return false;
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo ci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (api.CreateSemaphore(d,&si,nullptr,&slot.ready)!=VK_SUCCESS ||
            api.CreateFence(d,&ci,nullptr,&slot.complete)!=VK_SUCCESS) return false;
    }
    return true;
}
VkPipeline menu_pipeline(Surface &sc,const ef::OverlayItem &item) {
    auto [it,added]=sc.pipelines.try_emplace({item.vertex,item.pixel});
    if (!added) return it->second;
    auto d=rt->device;
    auto make=[&](const fs::path &path,VkShaderStageFlagBits stage)->VkShaderModule {
        std::string src;
        if (item.textInstances) src=ef::textShader;
        else {
            std::ifstream input(path);
            if (!input) return nullptr;
            src.assign(std::istreambuf_iterator<char>(input),{});
        }
        if (src.starts_with("\xef\xbb\xbf")) src.erase(0,3);
        std::string error;
        auto words=ef::compile_hlsl(src,stage,error);
        if (words.empty()) {rt->log<<"Menu shader: "<<error.substr(0,240)<<std::endl;return nullptr;}
        for (auto &r:ef::reflect(words).bindings) {
            if (r.set || !(r.binding==15 || r.binding==132 || r.binding==224)) return nullptr;
        }
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=words.size()*4;info.pCode=words.data();
        VkShaderModule m;
        return api.CreateShaderModule(d,&info,nullptr,&m)==VK_SUCCESS?m:nullptr;
    };
    VkPipelineShaderStageCreateInfo stages[]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,make(item.vertex,VK_SHADER_STAGE_VERTEX_BIT),"main"},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,make(item.pixel,VK_SHADER_STAGE_FRAGMENT_BIT),"main"}
    };
    if (stages[0].module && stages[1].module) {
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        VkViewport viewport{0,float(sc.extent.height),float(sc.extent.width),-float(sc.extent.height),0,1};
        VkRect2D scissor{{0,0},sc.extent};
        VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vs.viewportCount=1;vs.pViewports=&viewport;vs.scissorCount=1;vs.pScissors=&scissor;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable=VK_TRUE;
        blend.srcColorBlendFactor=item.textInstances?VK_BLEND_FACTOR_ONE:VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
        blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount=1;cb.pAttachments=&blend;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pi.stageCount=2;pi.pStages=stages;pi.pVertexInputState=&vi;pi.pInputAssemblyState=&ia;pi.pViewportState=&vs;
        pi.pRasterizationState=&rs;pi.pMultisampleState=&ms;pi.pColorBlendState=&cb;pi.layout=sc.layout;pi.renderPass=sc.pass;
        if (api.CreateGraphicsPipelines(d,nullptr,1,&pi,nullptr,&it->second)!=VK_SUCCESS) it->second=nullptr;
    }
    for (auto &s:stages) if (s.module) api.DestroyShaderModule(d,s.module,nullptr);
    return it->second;
}

static bool record_menu(Surface &sc,SurfaceSlot &slot,const std::vector<ef::OverlayItem> &items);

VkSemaphore paint(VkQueue queue,const VkPresentInfoKHR &present) {
    const auto &items=rt->scripts.overlay();
    if (items.empty()) return {};
    Timing::Measure timer{rt->menuCost};
    auto surface=rt->surfaces.find(present.pSwapchains[0]);
    auto q=rt->queues.find(queue);
    if (surface==rt->surfaces.end() || q==rt->queues.end() || q->second>=rt->families.size() ||
        !(rt->families[q->second].queueFlags&VK_QUEUE_GRAPHICS_BIT)) return {};
    auto &sc=surface->second;
    auto d=rt->device;
    if (rt->reloadUI.exchange(false)) {
        for (auto &[_,target]:rt->surfaces) {
            for (auto &slot:target.slots) {
                if (slot.submitted && api.WaitForFences(d,1,&slot.complete,VK_TRUE,UINT64_MAX)!=VK_SUCCESS) return {};
                slot.recordedFrame=0;
            }
            for (auto &[_,pipeline]:target.pipelines) if (pipeline) api.DestroyPipeline(d,pipeline,nullptr);
            target.pipelines.clear();
        }
    }
    if (sc.failed) return {};
    if (!sc.pass && !make_surface(present.pSwapchains[0],sc,q->second)) {
        sc.failed=true;
        rt->log<<"Menu render pass initialization failed"<<std::endl;return {};
    }
    if (sc.family!=q->second || present.pImageIndices[0]>=sc.slots.size()) return {};
    auto &slot=sc.slots[present.pImageIndices[0]];
    if (slot.submitted && api.WaitForFences(d,1,&slot.complete,VK_TRUE,UINT64_MAX)!=VK_SUCCESS) return {};
    slot.submitted=false;
    // Each swapchain image has its own framebuffer, uniform page and
    // descriptor sets. Extra presents for one game frame can use the same
    // commands after that specific image's previous submission completed.
    if (slot.recordedFrame!=rt->frame || !slot.recordedFrame) {
        slot.recordedFrame=0;
        if (!record_menu(sc,slot,items)) return {};
        slot.recordedFrame=rt->frame;
        ++rt->menuRecordings;
    } else {
        ++rt->menuReplays;
        if (!rt->replayedOnce) {
            rt->log<<"Menu commands reused"<<std::endl;
            rt->replayedOnce=true;
        }
    }
    if (api.ResetFences(d,1,&slot.complete)!=VK_SUCCESS) return {};
    std::vector<VkPipelineStageFlags> waits(present.waitSemaphoreCount,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount=present.waitSemaphoreCount;submit.pWaitSemaphores=present.pWaitSemaphores;
    submit.pWaitDstStageMask=waits.data();submit.commandBufferCount=1;submit.pCommandBuffers=&slot.command;
    submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&slot.ready;
    if (api.QueueSubmit(queue,1,&submit,slot.complete)!=VK_SUCCESS) return {};
    slot.submitted=true;
    if (rt->traceMenu) rt->log<<"Menu present frame="<<rt->frame<<" submitted"<<std::endl;
    return slot.ready;
}

static bool record_menu(Surface &sc,SurfaceSlot &slot,const std::vector<ef::OverlayItem> &items) {
    auto d=rt->device;
    auto cmd=slot.command;
    if (api.ResetCommandPool(d,slot.pool,0)!=VK_SUCCESS) return false;
    reset_recording(cmd,false);
    auto &recording=rt->recordings[cmd];
    constexpr VkDescriptorType types[]={VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,VK_DESCRIPTOR_TYPE_SAMPLER};
    if (slot.sets.size()<items.size()) {
        const auto n=std::bit_ceil(u32(items.size()));
        const VkDescriptorPoolSize sizes[]={{types[0],n},{types[1],n},{types[2],n}};
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.maxSets=n;pci.poolSizeCount=3;pci.pPoolSizes=sizes;
        std::vector<VkDescriptorSetLayout> layouts(n,sc.descriptors);
        std::vector<VkDescriptorSet> sets(n);
        VkDescriptorPool pool{};
        if (api.CreateDescriptorPool(d,&pci,nullptr,&pool)!=VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=n;alloc.pSetLayouts=layouts.data();
        if (api.AllocateDescriptorSets(d,&alloc,sets.data())!=VK_SUCCESS) {
            api.DestroyDescriptorPool(d,pool,nullptr);
            return false;
        }
        if (slot.descriptorPool) api.DestroyDescriptorPool(d,slot.descriptorPool,nullptr);
        slot.descriptorPool=pool;
        slot.sets=std::move(sets);
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (api.BeginCommandBuffer(cmd,&begin)!=VK_SUCCESS) return false;
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass=sc.pass;rp.framebuffer=slot.framebuffer;rp.renderArea.extent=sc.extent;
    api.CmdBeginRenderPass(cmd,&rp,VK_SUBPASS_CONTENTS_INLINE);
    VkPipeline bound{};
    size_t index=0;
    for(const auto &item:items) {
        auto pipeline=menu_pipeline(sc,item);
        if (!pipeline) continue;
        auto texture=rt->kernels.image(item.image);
        if (!texture) continue;
        auto params=stream(cmd,{reinterpret_cast<const unsigned char*>(item.params.data()),sizeof(item.params)});
        if (!params.buffer) continue;
        auto set=slot.sets[index++];
        recording.pins.push_back(texture);
        VkDescriptorBufferInfo buf{params.buffer,params.offset,sizeof(item.params)};
        auto sampled=texture->sampled(item.image.viewFormat);
        if (!sampled) continue;
        VkDescriptorImageInfo img{sc.sampler,sampled,VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet writes[3]{};
        const u32 regs[]={15,132,224};
        for(u32 i=0;i<3;++i) {
            auto &w=writes[i];
            w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet=set;w.dstBinding=regs[i];w.descriptorCount=1;
            w.descriptorType=types[i];w.pBufferInfo=&buf;w.pImageInfo=&img;
        }
        api.UpdateDescriptorSets(d,3,writes,0,nullptr);
        if (pipeline!=bound) api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,bound=pipeline);
        api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,sc.layout,0,1,&set,0,nullptr);
        api.CmdDraw(cmd,item.count,item.textInstances?item.textInstances:1,item.start,0);
    }
    api.CmdEndRenderPass(cmd);
    return api.EndCommandBuffer(cmd)==VK_SUCCESS && bound;
}
