// CPU-only, with typed Vulkan dispatch counters. No loader or physical device.
#include "restore_fixture.h"
#include <iostream>
#include "vulkan/runtime_state.h"

namespace ef::ttl {
// The fake ticket starts exactly after shader, buffer and set ownership have
// been checked. Those paths are covered separately by ttl_replay_tests.
struct ReserveFixture {
    using Job=PreparedBatch;
    using Tickets=std::vector<Job::Ticket>;
    static constexpr VkExtent2D size{4,2};
    VkCommandBuffer cmd=reserve_test::spy.handle<VkCommandBuffer>();
    VkDevice device=reserve_test::spy.handle<VkDevice>();
    std::shared_ptr<LayerPool> pool;
    std::shared_ptr<LayerFrame> frame;
    std::shared_ptr<ReplayPipeline> link;
    reserve_test::RestoreFixture game;
    vk::Recording &recording=game.recordings[cmd];
    BatchTarget target;
    Tickets tickets;

    explicit ReserveFixture(reserve_test::Raster mode=reserve_test::Raster::ViewCount) {
        using namespace reserve_test;
        auto &api=vk::api;
        api.CreateDescriptorPool=create;
        api.DestroyDescriptorPool=drop;api.DestroyPipelineLayout=drop;
        game.setup(cmd,device,mode);
        VkPhysicalDeviceMemoryProperties mem{};
        mem.memoryTypeCount=1;mem.memoryTypes[0].propertyFlags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        pool=std::make_shared<LayerPool>(device,get,mem,32768);
        frame=pool->begin(7,size);
        CHECK(frame->reserve(1)==VK_SUCCESS);
        CaptureRecipe recipe;
        recipe.vertex={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,
                       VK_SHADER_STAGE_VERTEX_BIT,spy.handle<VkShaderModule>(),"main"};
        recipe.lit={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,
                    VK_SHADER_STAGE_FRAGMENT_BIT,spy.handle<VkShaderModule>(),"main"};
        recipe.layout=spy.handle<VkPipelineLayout>();recipe.extras=spy.handle<VkDescriptorSetLayout>();
        link=std::shared_ptr<ReplayPipeline>(new ReplayPipeline);
        link->layout=std::make_shared<vk::PipelineLayout>();
        link->layout->d=device;link->layout->extended=recipe.layout;link->layout->extras=1;
        link->input.extent=size;
        link->capture=std::make_shared<Capture>();
        CHECK(link->capture->create(*frame->compatible(),recipe,MaskCode{{1},1})==VK_SUCCESS);
        target.device=device;target.pass=spy.handle<VkRenderPass>();target.framebuffer=spy.handle<VkFramebuffer>();
        target.frame=7;target.area.extent=size;target.samples=VK_SAMPLE_COUNT_1_BIT;
        target.color={1,0,0,4,2,26};target.depth={2,0,0,4,2,40};
        target.colorView=spy.handle<VkImageView>();target.depthView.view=spy.handle<VkImageView>();
        target.lifetime=std::make_shared<int>(1);
        target.enter=[](VkCommandBuffer,const BatchTarget &) noexcept {++spy.enter;++spy.commands;};
        target.leave=[](VkCommandBuffer,const BatchTarget &) noexcept {tail.step=0;++spy.leave;++spy.commands;};
        std::unique_ptr<Compositor> out;
        CHECK(Compositor::create(out,device,get,target.pass,0,Shaders{{1},{2}})==VK_SUCCESS);
        CHECK(spy.exact);
        target.compositor=std::move(out);
        for (U i=0;i<5;++i) {
            auto ticket=std::make_shared<Replay>();
            ticket->cmd=cmd;ticket->pipeline=link;ticket->frame=frame;
            ticket->pinIndex=recording.pins.size();
            ticket->ib={spy.handle<VkBuffer>(),0};ticket->indexType=VK_INDEX_TYPE_UINT32;
            ticket->streams.push_back({0,{spy.handle<VkBuffer>(),0}});
            if (mode==Raster::Fixed) ticket->streams.push_back({2,{spy.handle<VkBuffer>(),16}});
            ticket->sets.push_back({spy.handle<VkDescriptorSet>(),{256}});
            auto &d=ticket->draw;
            d.count=3*(i+1);d.first=i*6;d.start=i+2;
            d.params={spy.handle<VkBuffer>(),0,16};
            d.mask.view=spy.handle<VkImageView>();d.cutout.view=spy.handle<VkImageView>();
            recording.pins.push_back(ticket);
            tickets.emplace_back(ticket);
        }
    }

    void reset() {
        for (auto p:recording.descriptors) vk::api.DestroyDescriptorPool(device,p,nullptr);
        recording.descriptors.clear();
        recording.pins.clear();
    }
    ~ReserveFixture() {reset();}

    VkResult prepare(Job::Token &token,u32 count) {
        return Job::prepare(token,cmd,game.live(),{tickets.data(),count},target,vk::api);
    }
    void failures() {
        using namespace reserve_test;
        Job::Token token;
        auto unchanged=[&] {
            CHECK(!spy.commands && !spy.pools && spy.images==2 && pool->residentBytes()==8192);
            CHECK(frame->samples().empty() && frame->allocated()==1 && token.expired());
            CHECK(recording.descriptors.empty() && recording.pins.size()==tickets.size());
        };
        pool->setHeadroom(24576);
        for (U fail:{1u,3u,5u}) {
            spy.reset();spy.fail=fail;
            CHECK(prepare(token,4)==VK_ERROR_OUT_OF_POOL_MEMORY);
            CHECK(spy.sets==fail && spy.updates==fail-1);
            unchanged();
        }
        spy.reset();spy.failPool=true;
        CHECK(prepare(token,4)==VK_ERROR_OUT_OF_DEVICE_MEMORY);unchanged();
        spy.reset();pool->setHeadroom(24575);
        CHECK(prepare(token,4)==VK_ERROR_OUT_OF_DEVICE_MEMORY);unchanged();
        pool->setHeadroom(24576);
        const auto good=target;
        auto fail=[&] {CHECK(prepare(token,4)!=VK_SUCCESS);unchanged();target=good;};
        target.depthView.view={};fail();
        target.depthView.layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;fail();
        target.depth.serial=target.color.serial;fail();
        target.depthView=frame->compatible()->samples().front.depth;fail();
        target.samples=VK_SAMPLE_COUNT_4_BIT;fail();
        target.color.width=5;fail();
        target.color.format=40;fail();
        target.framebuffer={};fail();
        target.enter=nullptr;fail();
        target.subpass=1;fail();
        link->input.flip=true;fail();link->input.flip=false;
        auto end=std::static_pointer_cast<Replay>(recording.pins[3]);
        auto params=end->draw.params;
        end->draw.params.buffer={};fail();end->draw.params=params;
        const auto bind=vk::api.CmdBindVertexBuffers;
        vk::api.CmdBindVertexBuffers=nullptr;fail();vk::api.CmdBindVertexBuffers=bind;
        for (U i:{0u,2u,3u}) {
            auto pin=std::move(recording.pins[i]);fail();recording.pins[i]=std::move(pin);
        }
        auto ticket=tickets[2];tickets[2].reset();fail();tickets[2]=ticket;
        std::swap(tickets[0],tickets[1]);fail();std::swap(tickets[0],tickets[1]);
        std::cout<<"reserveFailures=first,middle,composite,pool,budget,state,target,ticket commands=0\n";
    }

    void restoreFailures() {
        using namespace reserve_test;
        spy.reset();
        Job::Token token;
        auto &s=game.commands.at(cmd);
        auto &g=game.pipelines.at(s.pipeline);
        auto &set=game.descriptors.sets.at(s.sets[0].set);
        U attempts=0;
        auto refuses=[&] {
            CHECK(prepare(token,4)!=VK_SUCCESS && token.expired());
            CHECK(!spy.commands && !spy.allocations && !spy.pools && recording.pins.size()==tickets.size());
            ++attempts;
        };
        auto reject=[&](auto &field,auto replacement) {
            auto save=field;field=replacement;refuses();field=save;
        };
        for (auto state:{VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,VK_DYNAMIC_STATE_VERTEX_INPUT_EXT,
                         VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE})
            CHECK(!inspect(tail.mode,state).serial);
        CHECK(inspect(tail.mode,VK_DYNAMIC_STATE_BLEND_CONSTANTS).blend);
        reject(g.dynamicBlend,true);
        reject(s.blendConstants,std::array<float,4>{.125f,.25f,.5f,.75f});
        reject(g.layout->restoreId,0u); // Push ranges or unsupported layout flags.
        reject(g.layout->restoreSets,1u);
        reject(g.restore.serial,18u);
        reject(g.dynamicDepth,1u);
        reject(s.restore.epoch,0u);
        reject(s.restore.strides,1u);
        reject(s.restore.viewportCount,nullptr);
        reject(s.raster.viewport.value.height,0.f);
        reject(s.raster.scissor.value.offset.x,-1);
        reject(s.bindIndex2,nullptr);
        reject(s.bindVertices2,nullptr);
        reject(s.type,VK_INDEX_TYPE_UINT8);
        reject(s.ib.offset,VkDeviceSize(13));
        reject(s.indexSize,VkDeviceSize(4096));
        reject(s.indexSize,VkDeviceSize(127));
        reject(s.vb[2].buffer,VK_NULL_HANDLE);
        reject(s.sizes[0],VkDeviceSize(4096));
        reject(s.sets[0].offsets[1],257u);
        reject(s.sets[1].offsets[0],4096u);
        reject(set.values.at(0).buffer.range,VkDeviceSize(VK_WHOLE_SIZE));
        reject(set.values.at(1).bufferStamp,0u);
        reject(set.shape->replayBindings,false);
        reject(set.shape->bindings[0].dynamicFirst,1u);
        reject(set.pool,VK_NULL_HANDLE);
        auto last=std::static_pointer_cast<Replay>(recording.pins[3]);
        reject(last->streams[0].slot,3u); // No prior VB for a slot overwritten by the final replay.
        reject(last->streams[0].slot,16u);

        std::cout<<"restoreRefusals="<<attempts<<" commands=0 allocations=0\n";
    }

    void changed() {
        using namespace reserve_test;
        spy.reset();
        Job::Token token;
        CHECK(prepare(token,1)==VK_SUCCESS);
        U attempts=0;
        auto refuses=[&] {CHECK(!token.submit(cmd,game.live(),target) && !spy.commands);++attempts;};
        auto remove=[&](auto &registry,auto key) {
            auto saved=registry.extract(key);CHECK(!saved.empty());refuses();registry.insert(std::move(saved));
        };
        remove(game.recordings,cmd);
        remove(game.commands,cmd);
        remove(game.pipelines,tail.pipeline);
        remove(game.descriptors.sets,tail.sets[1]);
        remove(game.buffers,tail.ib);
        auto &s=game.commands.at(cmd);
        auto &g=game.pipelines.at(s.pipeline);
        auto changed=[&](auto &field,auto value) {
            auto saved=field;field=value;refuses();field=saved;
        };
        changed(s.restore.epoch,s.restore.epoch+1);
        changed(s.restore.revision,s.restore.revision+1);
        changed(g.restore.serial,g.restore.serial+1);
        changed(g.restore.topology,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        changed(g.layout->layout,spy.handle<VkPipelineLayout>());
        changed(game.descriptors.sets.at(tail.sets[0]).version,1000u);
        for (auto b:{tail.ib,tail.vb0,tail.vb2,game.cb}) changed(game.buffers.at(b).serial,1000u);
        changed(s.sets[0].offsets[1],768u);
        changed(s.vb[0].offset,VkDeviceSize(64));
        changed(s.strides[2],VkDeviceSize(16));
        changed(s.raster.viewport.value.height,8.f);
        changed(s.raster.scissor.value.extent.width,9u);
        changed(s.restore.viewportCount,nullptr);
        changed(std::static_pointer_cast<Replay>(recording.pins[0])->streams[0].slot,3u);
        s.restore.reject();
        refuses();
        std::cout<<"staleBeforeCapture="<<attempts<<" commands=0\n";
    }

    void mode() {
        using namespace reserve_test;
        spy.reset();
        Job::Token token;
        CHECK(prepare(token,1)==VK_SUCCESS && token.submit(cmd,game.live(),target));
        game.verify();
    }

    void blend() {
        using namespace reserve_test;
        spy.reset();
        auto &s=game.commands.at(cmd);
        auto &g=game.pipelines.at(s.pipeline);
        g.restore.blend=g.dynamicBlend=true;
        Job::Token token;
        CHECK(prepare(token,1)!=VK_SUCCESS && !spy.commands && !spy.allocations);
        constexpr std::array<float,4> values{.125f,.25f,.5f,.75f};
        s.blendConstants=values;
        const auto prior=vk::api.CmdSetBlendConstants;
        vk::api.CmdSetBlendConstants=nullptr;
        CHECK(prepare(token,1)!=VK_SUCCESS && !spy.commands && !spy.allocations);
        vk::api.CmdSetBlendConstants=[](VkCommandBuffer cmd,const float *rgba) {
            const std::array<float,4> expected{.125f,.25f,.5f,.75f};
            if (tail.check(cmd,8)) spy.exact&=std::equal(expected.begin(),expected.end(),rgba);
        };
        CHECK(prepare(token,1)==VK_SUCCESS);
        s.blendConstants->front()=.25f;
        CHECK(!token.submit(cmd,game.live(),target) && !spy.commands);
        s.blendConstants=values;
        CHECK(token.submit(cmd,game.live(),target) && spy.exact && tail.step==9);
        vk::api.CmdSetBlendConstants=prior;
        std::cout<<"blendRestored=4 staleBlend=refused\n";
    }

    void success() {
        using namespace reserve_test;
        for (U count:{4u,1u,2u,3u,5u}) {
            spy.reset();
            Job::Token token;
            CHECK(prepare(token,count)==VK_SUCCESS);
            CHECK(!spy.commands && spy.sets==count+1 && spy.capacity==count+1 && spy.updates==count+1);
            const auto allocations=spy.allocations,updates=spy.updates;
            auto stale=target;
            ++stale.color.serial;
            CHECK(!token.submit(cmd,game.live(),stale) && !spy.commands);
            auto last=std::move(recording.pins[count-1]);
            CHECK(!token.submit(cmd,game.live(),target) && !spy.commands);
            recording.pins[count-1]=std::move(last);

            CHECK(token.submit(cmd,game.live(),target));

            game.verify();
            CHECK(spy.allocations==allocations && spy.updates==updates && spy.exact);
            CHECK(spy.draws==4*count && spy.layers==std::min(count,maxPairs));
            CHECK(spy.loads==(count>4?2u:0u) && spy.enter==1 && spy.leave==1);
            const auto calls=spy.commands;
            CHECK(!token.submit(cmd,game.live(),target) && spy.commands==calls);
        }
        std::cout<<"pairs=1,2,3,4 fifth=load vulkanAllocationsDuringCommit=0\n";

    }

    void stale() {
        using namespace reserve_test;
        spy.reset();
        Job::Token a,b;
        CHECK(prepare(a,4)==VK_SUCCESS);
        frame->consumed();
        CHECK(!a.submit(cmd,game.live(),target) && !spy.commands);
        CHECK(prepare(b,4)==VK_SUCCESS);
        CHECK(!b.submit(VK_NULL_HANDLE,game.live(),target) && !spy.commands);
        const auto poolRef=recording.descriptors.back();
        recording.descriptors.back()={};
        CHECK(!b.submit(cmd,game.live(),target) && !spy.commands);
        recording.descriptors.back()=poolRef;
        reset();
        CHECK(b.expired() && !b.submit(cmd,game.live(),target) && !spy.commands && !spy.pools);
        std::cout<<"staleFrame=refused staleRecording=refused commands=0\n";
    }

    void cold() {
        using namespace reserve_test;
        spy.reset();
        pool->release();
        frame=pool->begin(target.frame,size);
        for (auto &pin:recording.pins) std::static_pointer_cast<Replay>(pin)->frame=frame;
        CHECK(!frame->allocated() && !spy.images);
        Job::Token token;
        spy.fail=5;
        CHECK(prepare(token,4)==VK_ERROR_OUT_OF_POOL_MEMORY);
        CHECK(!frame->allocated() && !pool->residentBytes() && !spy.images && !spy.commands && !spy.pools);
        spy.reset();
        CHECK(prepare(token,4)==VK_SUCCESS);
        pool->release();
        CHECK(!token.submit(cmd,game.live(),target) && !spy.commands);
        std::cout<<"coldRollback=0 retiredFrame=refused\n";
    }
};
}

namespace {
void guard_calls() {
    using namespace ef;
    using namespace reserve_test;
    auto registry=std::make_unique<vk::Runtime>();
    vk::rt=registry.get();
    vk::track_meshes=true;
    registry->setRestoreTracking(true);
    const auto cmd=spy.handle<VkCommandBuffer>();
    auto &trace=registry->commands[cmd].restore;
    spy.reset();
    trace.epoch=1;
    auto pushCall=reinterpret_cast<PFN_vkCmdPushConstants>(vk::guardRestore<true>("vkCmdPushConstants",
        reinterpret_cast<PFN_vkVoidFunction>(reserve_test::push)));
    const U value=31;
    pushCall(cmd,tail.layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(value),&value);
    CHECK(!trace.epoch && spy.commands==1 && spy.layers==value);
    trace.epoch=2;
    auto topology=reinterpret_cast<PFN_vkCmdSetPrimitiveTopologyEXT>(vk::guardRestore<false>(
        "vkCmdSetPrimitiveTopologyEXT",reinterpret_cast<PFN_vkVoidFunction>(Command<PFN_vkCmdSetPrimitiveTopologyEXT>::call)));
    topology(cmd,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    CHECK(!trace.epoch && spy.commands==2);
    trace.epoch=3;
    CHECK(vk::onEndCommandBuffer([](VkCommandBuffer){return VK_SUCCESS;},cmd)==VK_SUCCESS);
    CHECK(!trace.epoch);
    trace.epoch=4;
    registry->setRestoreTracking(false);
    CHECK(!trace.epoch);
    vk::track_meshes=false;
    vk::rt=nullptr;
}
}

int main() {
    try {
        guard_calls();
        {
            ef::ttl::ReserveFixture f;
            f.restoreFailures();f.failures();f.success();f.stale();
        }
        {
            ef::ttl::ReserveFixture f;
            f.changed();
        }
        {
            ef::ttl::ReserveFixture f;
            f.blend();
        }
        for (auto mode:{reserve_test::Raster::Fixed,reserve_test::Raster::ClipCount}) {
            ef::ttl::ReserveFixture f(mode);
            f.mode();
        }
        std::cout<<"restoreModes=fixed,viewCount,clipCount sets=2 dynamicOffsets=3 vb=0,2 ib=16,32\n";
        {
            ef::ttl::ReserveFixture f;
            f.cold();
        }
        CHECK(!reserve_test::spy.images && !reserve_test::spy.pools);
        return 0;
    } catch (const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
