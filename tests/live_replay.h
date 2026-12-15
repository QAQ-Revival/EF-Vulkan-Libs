#pragma once
#include "live_composite.h"

namespace ttl_test::batch {
inline void queueMesh(VkCommandBuffer cmd,Resources &r,const ReplayCode &code,
                      VkImageView colour,VkImageView depth,U i) {
    Game game(code,i!=0);
    game.viewport.width=float(screen.width);game.viewport.height=float(screen.height);
    game.scissor.extent=screen;
    game.build(r);
    auto &g=game.graphics;
    auto shader=[&](const std::vector<U> &words) {
        auto shader=std::make_shared<vk::GraphicsShader>();
        shader->original=words;shader->replayable=true;shader->device=r.d;
        return shader;
    };
    g.pixelSource=shader(code.original);
    g.pixelSource->effects=true;g.pixelSource->rain=code.tap;g.pixelSource->fadeOperand=code.fade;
    g.recipe->sources={shader(code.vertex),g.pixelSource};
    auto &s=game.state;
    s.restore.epoch=14;
    s.passScope.begin({VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,Images::depthLayout},{{0,0},screen});
    s.dynamicTargets.known=true;s.dynamicTargets.colors=3;s.dynamicTargets.depth=true;
    s.dynamicTargets.slots[0]={0,26};s.dynamicTargets.slots[8]={8,40};
    s.dynamicViews[0]=colour;s.dynamicViews[8]=depth;
    auto &draw=game.batch;
    draw.start=0;
    if (i) draw.ib.offset+=3*sizeof(U);
    else s.ib.offset+=3*sizeof(uint16_t);
    draw.draw.first=0;
    Packet packet{Slots{},draw.draw,1,0};
    packet.cutout.data=std::make_shared<ef::Data>();
    packet.cutout.data->image=true;
    packet.opacity=std::make_shared<Opacity>(Opacity{{},i?.5f:1.f,0,false,true});
    vk::observe_translucent(s,g,packet,draw);
    vk::queue_layer(cmd,s,g,packet,draw);
    CHECK(draw.indirect.buffer);
}

inline void runLive(Device &dev,const ReplayCode &code,bool validCopy) {
    const auto cmd=dev.cmd;
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(dev.gpu,&props);
    auto scene=std::make_shared<Scene>();
    LiveScene output;
    LiveRegistry active(dev);
    auto &runtime=*active.runtime;
    auto &cache=runtime.replaySamplers;
    cache.start(dev.d,vkCreateSampler,vkDestroySampler,props.limits.maxSamplerAllocationCount);
    runtime.uniformRefAlignment=props.limits.minUniformBufferOffsetAlignment;
    runtime.storageRefAlignment=props.limits.minStorageBufferOffsetAlignment;
    Registry registry;
    registry.device=dev.d;
    scene->init(dev,code,cache);
    auto &r=*scene->source;
    runtime.fxLayout=r.shapes[2];
    // Equivalent zero-based instance draws with the same shader inputs.
    auto data=geometry();
    data.params[1].value[3]+=2*data.params[1].value[2];
    data.params[2].value[3]+=5*data.params[2].value[2];
    void *mapped{};
    VK(vkMapMemory(r.d,r.memory,0,sizeof(data),0,&mapped));
    std::memcpy(mapped,&data,sizeof(data));vkUnmapMemory(r.d,r.memory);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cmd,&begin));
    r.images.upload(cmd);
    output.upload(dev,*scene);

    auto &record=runtime.recordings[cmd];
    auto attach=[&](const Image &img,U format,U serial) {
        auto &entry=runtime.desc.images[img.image];
        entry={screen.width,screen.height,1,format,0,serial};
        entry.singleSample=true;entry.sampleable=true;entry.layers=1;
        runtime.desc.imageViews[img.views[0]]={img.image,format,0,serial+50,0,1,1,{}};
    };
    attach(output.colour,26,21);
    attach(scene->tiles.depth,40,22);
    runtime.budget.limit=2ull<<30;runtime.budget.next=1;
    auto ledger=provision(dev,scene->source,cache,runtime.desc);
    ledger.screen=screen;
    for (U i=0;i<2;++i) {
        record.replay=std::make_shared<ttl::ReplayResources>(ledger);
        queueMesh(cmd,r,code,output.colour.views[0],scene->tiles.depth.views[0],i);
        record.replay.reset();
    }
    CHECK(record.pending && runtime.metrics.ttlArmed==2);
    auto keep=record.pending;
    auto &pending=*keep;
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType=VK_QUERY_TYPE_OCCLUSION;qi.queryCount=1;
    VkQueryPool queries{};
    VK(vkCreateQueryPool(dev.d,&qi,nullptr,&queries));
    vkCmdResetQueryPool(cmd,queries,0,1);
    r.begin(cmd,0);
    std::swap(runtime.desc,registry.descriptors);
    registry.bindProbe(*scene,code,cmd);
    runtime.commands.swap(registry.commands);
    runtime.pipelines.swap(registry.pipelines);
    runtime.buffers.swap(registry.buffers);
    std::swap(runtime.desc,registry.descriptors);
    auto &s=runtime.commands.at(cmd);
    s.passScope.serial=1;
    vkCmdBeginQuery(cmd,queries,0,0);
    for (const auto &where:pending.fallback)
        vkCmdDrawIndexedIndirect(cmd,where.buffer,where.offset,1,sizeof(VkDrawIndexedIndirectCommand));
    vkCmdEndQuery(cmd,queries,0);
    vk::onCmdEndRenderPass(vkCmdEndRenderPass,cmd);
    CHECK(pending.litEnded && !pending.submitted);

    // Supply the recognised copy metadata. The real pass-end hook must
    // perform all validation and composition before it switches off the
    // earlier indirect draws. A mismatched depth view keeps them both.
    r.begin(cmd,1);
    s.passScope.serial=2;
    s.passScope.direct=true;
    s.passScope.area={{0,0},screen};
    vk::mark_copy(cmd,s,{nullptr,validCopy?pending.depthView:r.images.depths.views[0],Images::depthLayout});
    CHECK(!pending.submitted);
    vk::onCmdEndRenderPass(vkCmdEndRenderPass,cmd);
    CHECK(pending.submitted==validCopy);
    CHECK(runtime.metrics.ttlCommitted==(validCopy?2:0));
    CHECK(runtime.metrics.ttlKept==(validCopy?0:2));
    output.download(cmd,scene->tiles);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(dev.queue,1,&si,VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(dev.queue));
    U samples=0;
    VK(vkGetQueryPoolResults(dev.d,queries,0,1,sizeof(samples),&samples,sizeof(samples),VK_QUERY_RESULT_WAIT_BIT));
    vkDestroyQueryPool(dev.d,queries,nullptr);
    std::cout<<"copyMatch="<<validCopy<<" opaqueSamples="<<samples<<'\n';
    CHECK(validCopy?!samples:samples>0);
    output.check(scene->tiles,validCopy);
    VK(vkResetCommandPool(dev.d,dev.pool,0));
    vk::reset_recording(cmd,true);
    runtime.transparency.reset();
    cache.close();
}
} // namespace ttl_test::batch
