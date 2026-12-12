// Render targets are properties of a subpass or a dynamic rendering
// instance. A fragment shader can declare outputs that are not attached.
static void remember_pass(VkRenderPass pass,const auto &info) {
    std::vector<PassTargets> subpasses(info.subpassCount);
    for (u32 i=0;i<info.subpassCount;++i) {
        const auto &sub=info.pSubpasses[i];
        auto &targets=subpasses[i];
        targets.known=true;
        auto attach=[&](u32 slot,u32 index) {
            if (index>=info.attachmentCount) return;
            targets.slots[slot]={index,ef::dxgi_format(info.pAttachments[index].format)};
            if (slot==8) targets.depth=true;
            else targets.colors|=1u<<slot;
        };
        for (u32 j=0;j<sub.colorAttachmentCount && j<8;++j) attach(j,sub.pColorAttachments[j].attachment);
        if (sub.pDepthStencilAttachment) attach(8,sub.pDepthStencilAttachment->attachment);
    }
    std::unique_lock lock(rt->guard);
    rt->desc.passes[pass]=std::move(subpasses);
}
VkResult VKAPI_CALL onCreateRenderPass(VkDevice d,const VkRenderPassCreateInfo *i,const VkAllocationCallbacks *a,VkRenderPass *pass) {
    auto result=api.CreateRenderPass(d,i,a,pass);
    if (result==VK_SUCCESS && d==active.load()) remember_pass(*pass,*i);
    return result;
}
VkResult onCreateRenderPass2(PFN_vkCreateRenderPass2 next,VkDevice d,const VkRenderPassCreateInfo2 *i,
                              const VkAllocationCallbacks *a,VkRenderPass *pass) {
    auto result=next(d,i,a,pass);
    if (result==VK_SUCCESS && d==active.load()) remember_pass(*pass,*i);
    return result;
}
void VKAPI_CALL onDestroyRenderPass(VkDevice d,VkRenderPass pass,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->desc.passes.erase(pass);}
    api.DestroyRenderPass(d,pass,a);
}
VkResult VKAPI_CALL onCreateFramebuffer(VkDevice d,const VkFramebufferCreateInfo *i,const VkAllocationCallbacks *a,VkFramebuffer *fb) {
    auto result=api.CreateFramebuffer(d,i,a,fb);
    if (result==VK_SUCCESS && d==active.load()) {
        auto frame=std::make_shared<Framebuffer>();
        frame->extent={i->width,i->height};
        if (!(i->flags&VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT) && i->attachmentCount)
            frame->views.assign(i->pAttachments,i->pAttachments+i->attachmentCount);
        std::unique_lock lock(rt->guard);
        rt->desc.frames[*fb]=std::move(frame);
    }
    return result;
}
void VKAPI_CALL onDestroyFramebuffer(VkDevice d,VkFramebuffer fb,const VkAllocationCallbacks *a) {
    if (d==active.load()) {std::unique_lock lock(rt->guard);rt->desc.frames.erase(fb);}
    api.DestroyFramebuffer(d,fb,a);
}
static void bind_framebuffer(State &s,VkFramebuffer fb,const void *chain) {
    s.dynamicTargets.known=false;
    auto found=rt->desc.frames.find(fb);
    s.framebuffer=found==rt->desc.frames.end()?nullptr:found->second;
    if (!s.framebuffer || !s.framebuffer->views.empty()) return;
    for (auto *p=static_cast<const VkBaseInStructure *>(chain);p;p=p->pNext) {
        if (p->sType!=VK_STRUCTURE_TYPE_RENDER_PASS_ATTACHMENT_BEGIN_INFO) continue;
        auto &info=*reinterpret_cast<const VkRenderPassAttachmentBeginInfo *>(p);
        if (!info.attachmentCount) break;
        s.framebuffer=std::make_shared<Framebuffer>(*s.framebuffer);
        s.framebuffer->views.assign(info.pAttachments,info.pAttachments+info.attachmentCount);
        break;
    }
}
static void begin_pass(VkCommandBuffer cmd,const VkRenderPassBeginInfo &info) {
    if (!active.load()) return;
    std::unique_lock lock(rt->guard);
    bind_framebuffer(rt->commands[cmd],info.framebuffer,info.pNext);
}
void VKAPI_CALL onCmdBeginRenderPass(VkCommandBuffer cmd,const VkRenderPassBeginInfo *i,VkSubpassContents contents) {
    begin_pass(cmd,*i);
    api.CmdBeginRenderPass(cmd,i,contents);
}
void onCmdBeginRenderPass2(PFN_vkCmdBeginRenderPass2 next,VkCommandBuffer cmd,
                           const VkRenderPassBeginInfo *i,const VkSubpassBeginInfo *subpass) {
    begin_pass(cmd,*i);
    next(cmd,i,subpass);
}
void onCmdBeginRendering(PFN_vkCmdBeginRendering next,VkCommandBuffer cmd,const VkRenderingInfo *i) {
    if (active.load()) {
        std::unique_lock lock(rt->guard);
        auto &s=rt->commands[cmd];
        s.framebuffer.reset();
        auto &targets=s.dynamicTargets;
        targets={};targets.known=true;
        s.dynamicExtent=i->renderArea.extent;
        auto attach=[&](u32 slot,VkImageView view) {
            if (!view) return;
            s.dynamicViews[slot]=view;
            targets.slots[slot].attachment=slot;
            if (slot==8) targets.depth=true;
            else targets.colors|=1u<<slot;
            auto it=rt->desc.imageViews.find(view);
            if (it==rt->desc.imageViews.end()) return;
            targets.slots[slot].format=it->second.format;
            if (slot) return;
            auto image=rt->desc.images.find(it->second.image);
            if (image==rt->desc.images.end()) return;
            s.dynamicExtent={std::max(1u,image->second.width>>it->second.level),std::max(1u,image->second.height>>it->second.level)};
        };
        for (u32 j=0;j<i->colorAttachmentCount && j<8;++j) attach(j,i->pColorAttachments[j].imageView);
        if (i->pDepthAttachment) attach(8,i->pDepthAttachment->imageView);
    }
    next(cmd,i);
}
static ef::View target_view(const State &s,const PassTargets &targets,u32 slot) {
    const auto &ref=targets.slots[slot];
    if (ref.attachment==VK_ATTACHMENT_UNUSED) return {};
    auto image=std::make_shared<ef::Data>();
    auto extent=s.dynamicTargets.known?s.dynamicExtent:s.framebuffer?s.framebuffer->extent:VkExtent2D{};
    image->width=extent.width;image->height=extent.height;image->image=true;
    image->format="dxgi"+std::to_string(ref.format);
    VkImageView view{};
    if (s.dynamicTargets.known) view=s.dynamicViews[slot];
    else if (s.framebuffer && ref.attachment<s.framebuffer->views.size()) view=s.framebuffer->views[ref.attachment];
    auto found=rt->desc.imageViews.find(view);
    if (found!=rt->desc.imageViews.end()) {
        auto meta=rt->desc.images.find(found->second.image);
        if (meta!=rt->desc.images.end()) image->identify_game_view(meta->second.serial);
    }
    return {image,0,0,int16_t(400+slot)};
}
