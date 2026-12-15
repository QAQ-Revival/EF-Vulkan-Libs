#pragma once
#include "replay_batch_pixels.h"
#include "replay_game.h"
#include "replay_sets.h"
#include "vulkan/ttl/reserve.h"

namespace ttl_test::batch {
struct Scene {
    std::shared_ptr<Resources> source=std::make_shared<Resources>();
    TileImages tiles;
    VkPipelineLayout gameLayout{};
    VkPipeline probe{};

    void init(const Device &dev,const ReplayCode &code,ttl::SamplerCache &cache) {
        auto &r=*source;
        r.init(dev,code,cache);
        const auto data=geometry();
        void *mapped{};
        VK(vkMapMemory(r.d,r.memory,0,sizeof(data),0,&mapped));
        std::memcpy(mapped,&data,sizeof(data));
        vkUnmapMemory(r.d,r.memory);
        tiles.seed=background();
        tiles.create(dev,r.pass);
        // Download only the attachment slices actually used by this test.
        tiles.color.range.layerCount=tiles.color.region.imageSubresource.layerCount=1;
        r.images.output.range.layerCount=r.images.output.region.imageSubresource.layerCount=2;
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount=2;layout.pSetLayouts=r.shapes;
        VK(vkCreatePipelineLayout(dev.d,&layout,nullptr,&gameLayout));
        CHECK(gameLayout && r.layout->layout);
    }
    ~Scene() {
        if (probe) vkDestroyPipeline(source->d,probe,nullptr);
        if (gameLayout) vkDestroyPipelineLayout(source->d,gameLayout,nullptr);
    }
};

struct Registry {
    VkDevice device{};
    std::unordered_map<VkCommandBuffer,vk::Recording> recordings;
    std::unordered_map<VkCommandBuffer,vk::CommandState> commands;
    std::unordered_map<VkPipeline,vk::GraphicsPipeline> pipelines;
    vk::DescriptorState descriptors;
    std::unordered_map<VkBuffer,vk::Region> buffers;
    VkPhysicalDeviceLimits limits{};
    void reset() {
        for (auto &[_,record]:recordings)
            for (auto pool:record.descriptors) vkDestroyDescriptorPool(device,pool,nullptr);
        recordings.clear();
        commands.clear();
    }
    ~Registry() {reset();}
    ttl::LiveBindings live() {
        return {recordings,commands,pipelines,descriptors,buffers,
                limits.minUniformBufferOffsetAlignment,limits.minStorageBufferOffsetAlignment};
    }

    // Use the same two original descriptor sets as the game, with a separate
    // compatible layout. Capture uses private sets and different offsets.
    void bindProbe(Scene &scene,const ReplayCode &code,VkCommandBuffer cmd) {
        auto &r=*scene.source;
        Game game(code,true);
        game.stages[0].module=r.vs;game.stages[1].module=r.ps;
        game.ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        const VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount=2;dynamic.pDynamicStates=states;
        game.info.pDynamicState=&dynamic;
        game.info.layout=scene.gameLayout;game.info.renderPass=r.litPass;
        VK(vkCreateGraphicsPipelines(r.d,VK_NULL_HANDLE,1,&game.info,nullptr,&scene.probe));
        auto &g=pipelines[scene.probe];
        g.restore=vk::RestorePipeline::inspect(game.info,11);
        CHECK(g.restore.serial && g.restore.vertices==7);
        g.raster=g.restore.raster;g.layout=r.layout;
        g.layout->restoreId=12;g.layout->restoreSets=2;
        auto &region=buffers[r.data];
        region.memory=r.memory;region.size=sizeof(ReplayData);region.index=true;region.serial=13;
        auto &s=commands[cmd];
        s.pipeline=scene.probe;
        auto &trace=s.restore;
        trace.epoch=14;trace.bind(g.restore);trace.layout=g.layout->restoreId;
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,s.pipeline);
        s.sets[0]={r.sets[0],{256,probeStorage}};
        s.sets[1]={r.sets[1],{768}};
        for (U i=0;i<2;++i) {
            auto &set=descriptors.sets.at(r.sets[i]);
            for (auto &[_,entry]:set.values) if (entry.buffer.buffer==r.data) entry.bufferStamp=region.serial;
            trace.versions[i]=set.version=++descriptors.nextVersion;
            const auto &use=s.sets[i];
            vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,scene.gameLayout,i,1,
                                    &use.set,U(use.offsets.size()),use.offsets.data());
        }
        const VkDeviceSize offsets[]={offsetof(ProbeMesh,positions),offsetof(ProbeMesh,uv),offsetof(ProbeMesh,bones)};
        for (U i=0;i<3;++i) {
            s.vb[i]={r.data,probeBase+offsets[i]};
            trace.vertices[i]=region.serial;
            vkCmdBindVertexBuffers(cmd,i,1,&s.vb[i].buffer,&s.vb[i].offset);
        }
        s.ib={r.data,probeBase+offsetof(ProbeMesh,indices)};s.type=VK_INDEX_TYPE_UINT16;
        trace.index=region.serial;
        vkCmdBindIndexBuffer(cmd,s.ib.buffer,s.ib.offset,s.type);
        const VkViewport vp{0,2,4,-2,0,1};
        const VkRect2D clip{{0,0},{3,2}};
        s.raster.viewport.set(0,1,&vp,false);s.raster.scissor.set(0,1,&clip,false);
        trace.viewport=vkCmdSetViewport;trace.scissor=vkCmdSetScissor;
        vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&clip);
    }
};

inline ttl::BatchTarget targetFor(const std::shared_ptr<Scene> &scene,const ReplayCode &code) {
    auto &r=*scene->source;
    ttl::BatchTarget t;
    t.device=r.d;t.pass=r.pass;t.framebuffer=scene->tiles.fb[0];t.frame=1;
    t.area.extent=screen;t.samples=VK_SAMPLE_COUNT_1_BIT;
    t.color={21,0,0,screen.width,screen.height,2}; // RGBA32F
    t.depth={22,0,0,screen.width,screen.height,40}; // D32F
    t.colorView=scene->tiles.color.views[0];
    t.depthView={scene->tiles.depth.views[0],Images::depthLayout};
    t.lifetime=scene;
    std::unique_ptr<ttl::Compositor> compose;
    VK(ttl::Compositor::create(compose,r.d,vkGetDeviceProcAddr,r.pass,0,code.compose));
    t.compositor=std::move(compose);
    t.enter=[](VkCommandBuffer cmd,const ttl::BatchTarget &dst) noexcept {
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=dst.pass;begin.framebuffer=dst.framebuffer;begin.renderArea=dst.area;
        vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
    };
    t.leave=[](VkCommandBuffer cmd,const ttl::BatchTarget &) noexcept {vkCmdEndRenderPass(cmd);};
    return t;
}

template<class Enqueue>
void runPrepared(Device &dev,const ReplayCode &code,Enqueue enqueue) {
    const auto cmd=dev.cmd;
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(dev.gpu,&props);
    auto cache=std::make_unique<ttl::SamplerCache>();
    cache->start(dev.d,vkCreateSampler,vkDestroySampler,props.limits.maxSamplerAllocationCount);
    Registry registry;
    registry.device=dev.d;
    registry.limits=props.limits;
    auto &recording=registry.recordings[cmd];
    auto scene=std::make_shared<Scene>();
    scene->init(dev,code,*cache);
    auto &r=*scene->source;
    auto target=targetFor(scene,code);
    auto tile=ttl::Tile::plan(screen,bounds,original(false),registry.limits);
    CHECK(tile && tile->storage().offset.x==2 && tile->storage().offset.y==2);
    ttl::LayerPool layers(dev.d,vkGetDeviceProcAddr,dev.memory,64ull<<20);
    auto frame=layers.beginTiled(target.frame,*tile);
    CHECK(frame);
    VK(frame->reserve(1));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cmd,&bi));
    r.images.upload(cmd);
    scene->tiles.upload(cmd);
    using Batch=ttl::PreparedBatch;
    std::array<Batch::Ticket,2> tickets;
    {
        auto ledger=provision(dev,scene->source,*cache,registry.descriptors);
        ledger.screen=screen;
        ttl::ReplayOwners owners{*cache,registry.descriptors,vk::api};
        for (U i=0;i<2;++i) {
            tickets[i]=enqueue(recording,code,scene->source,ledger,frame,i,owners,false);
            CHECK(!tickets[i].expired());
        }
    }
    CHECK(recording.descriptors.size()==2 && frame->allocated()==1);
    r.begin(cmd,0);
    registry.bindProbe(*scene,code,cmd);
    vkCmdDrawIndexed(cmd,3,1,0,1,2);
    vkCmdEndRenderPass(cmd);

    Batch::Token token;
    VK(Batch::prepare(token,cmd,registry.live(),tickets,target,vk::api));
    CHECK(recording.descriptors.size()==3 && frame->allocated()==2);
    CHECK(token.submit(cmd,registry.live(),target));
    // No binding command, viewport update or scissor repair is permitted
    // between the batch and this draw. The pass itself only loads colour.
    r.begin(cmd,1);
    vkCmdDrawIndexed(cmd,3,1,0,1,2);
    vkCmdEndRenderPass(cmd);
    CHECK(!token.submit(cmd,registry.live(),target));
    scene->tiles.download(cmd);
    r.images.download(cmd);
    VK(vkEndCommandBuffer(cmd));

    std::weak_ptr<Scene> owner=scene;
    scene.reset();target={};frame.reset();
    CHECK(!owner.expired());
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(dev.queue,1,&si,VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(dev.queue));
    Readback result;
    {
        const auto held=owner.lock();
        CHECK(held);
        result.read(held->tiles,held->source->images);
    }
    VK(vkResetCommandPool(dev.d,dev.pool,0));
    registry.reset();
    CHECK(token.expired() && owner.expired() && tickets[0].expired() && tickets[1].expired());
    cache->close();
    verify(result);
}
}
