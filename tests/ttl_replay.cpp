#include "replay_game.h"
#include "replay_sets.h"
#include "replay_guards.h"
#include "replay_sampler.h"
#include "replay_batch.h"
#include "live_replay.h"
#include <utility>

#ifdef EF_ISOLATED_REPLAY
namespace ef::vk { Loader api{}; }
#endif

namespace ttl_test {
using Ticket=std::weak_ptr<const ttl::Replay>;
static U samplerCopies{};
VkResult VKAPI_CALL makeCopy(VkDevice d,const VkSamplerCreateInfo *info,const VkAllocationCallbacks *a,VkSampler *out) {
    ++samplerCopies;
    return vkCreateSampler(d,info,a,out);
}
VkResult VKAPI_CALL refuseSets(VkDevice,const VkDescriptorSetAllocateInfo *,VkDescriptorSet *) {
    return VK_ERROR_OUT_OF_POOL_MEMORY;
}

Ticket enqueue(vk::Recording &recording,const ReplayCode &code,const std::shared_ptr<Resources> &r,
               const ttl::ReplayResources &ledger,const std::shared_ptr<ttl::LayerFrame> &frame,U i,
               const ttl::ReplayOwners &context,bool testRejections=true) {
    Game game(code,i!=0);
    game.viewport.width=float(ledger.screen.width);
    game.viewport.height=float(ledger.screen.height);
    game.scissor.extent=ledger.screen;
    game.build(*r);
    auto vertex=std::make_shared<vk::GraphicsShader>();
    vertex->original=code.vertex;vertex->replayable=true;vertex->device=r->d;
    game.graphics.pixelSource=std::make_shared<vk::GraphicsShader>();
    game.graphics.pixelSource->original=code.original;game.graphics.pixelSource->replayable=true;
    game.graphics.pixelSource->effects=true;game.graphics.pixelSource->device=r->d;
    game.graphics.pixelSource->rain=code.tap;
    game.graphics.pixelSource->fadeOperand=code.fade;
    game.graphics.recipe->sources={vertex,game.graphics.pixelSource};
    auto build=[&] {
        return ttl::ReplayPipeline::build(game.graphics,game.state,game.batch,
            *frame->compatible(),code.mask,r->shapes[2],r,vk::api);
    };
    if (testRejections && i) {
        ++game.graphics.pixelSource->rain->loadWord;
        CHECK(!build());
        game.graphics.pixelSource->rain=code.tap;
        game.graphics.pixelSource->fadeOperand=code.fade+1;
        CHECK(!build());
        game.graphics.pixelSource->fadeOperand=code.fade;
        const auto alias=std::tuple{FragmentMode::MaskedGlow,true,false};
        game.graphics.noFade[alias]=game.batch.pipeline;
        CHECK(!build());
        game.graphics.noFade.erase(alias);
    }
    auto prepared=build();
    CHECK(prepared);
    ttl::CaptureDraw opacity;
    opacity.mask.view=r->images.colors.views[3];opacity.cutout.view=r->images.colors.views[i];
    opacity.params={r->data,256ull*(7+i),16};
    auto freeze=[&](const ttl::ReplayResources &sources) {
        return ttl::Replay::freeze(recording,game.graphics,game.state,game.batch,
                                   prepared,sources,frame,opacity,&context);
    };
    if (!testRejections) return freeze(ledger);
    const auto pins=recording.pins.size();
    checkDescriptors(game,*r,ledger,i,freeze);
    auto bad=ledger;
    bad.buffers.clear();
    CHECK(freeze(bad).expired());
    bad=ledger;bad.images.erase(opacity.cutout.view);
    CHECK(freeze(bad).expired());
    bad=ledger;bad.sets.at(game.batch.extra).owner.reset();
    CHECK(freeze(bad).expired());
    bad=ledger;bad.sets.at(game.state.sets[0].set).slot=1;
    CHECK(freeze(bad).expired());
    bad=ledger;bad.opacity.at({opacity.params.buffer,opacity.params.offset}).flags=0;
    CHECK(freeze(bad).expired());
    if (i) {
        game.batch.sets[0].original=r->sets[0];
        CHECK(freeze(ledger).expired());
        game.batch.sets[0].original=r->sets[1];
    }
    auto recipe=std::exchange(game.graphics.recipe,{});
    CHECK(freeze(ledger).expired());
    game.graphics.recipe=std::move(recipe);
    auto saved=game.state.sets[0].offsets;
    game.state.sets[0].offsets={UINT32_MAX};
    CHECK(freeze(ledger).expired());
    game.state.sets[0].offsets=std::move(saved);
    auto effective=game.batch.pipeline;
    game.batch.pipeline=VK_NULL_HANDLE;
    CHECK(freeze(ledger).expired());
    game.batch.pipeline=effective;
    CHECK(recording.pins.size()==pins);
    CHECK(samplerCopies==(i?2u:0u));
    // No raw sampler owner exists. A numeric game handle is insufficient.
    CHECK(ttl::Replay::freeze(recording,game.graphics,game.state,game.batch,
                              prepared,ledger,frame,opacity).expired());
    auto source=ledger;
    source.sets.erase(r->sets[0]);source.sets.erase(r->sets[1]);
    if (!i) {
        auto denied=context.api;
        denied.AllocateDescriptorSets=refuseSets;
        ttl::ReplayOwners failed{context.samplers,context.descriptors,denied};
        CHECK(ttl::Replay::freeze(recording,game.graphics,game.state,game.batch,
                                  prepared,source,frame,opacity,&failed).expired());
        CHECK(recording.descriptors.empty() && recording.pins.size()==pins);
    }
    auto result=i?fromRecording(recording,*r,source,freeze):freeze(source);
    CHECK(!result.expired());
    // Poison temporary vectors. Replay must not read this storage again.
    for (auto &set:game.state.sets) set.offsets.assign(64,0);
    for (auto &set:game.batch.sets) set.offsets.assign(64,UINT32_MAX);
    game.batch={};game.state={};
    return result;
}

void installDispatch() {
    vk::api.DestroyPipelineLayout=vkDestroyPipelineLayout;
    vk::api.DestroyDescriptorSetLayout=vkDestroyDescriptorSetLayout;
    vk::api.CreateDescriptorPool=vkCreateDescriptorPool;
    vk::api.DestroyDescriptorPool=vkDestroyDescriptorPool;
    vk::api.AllocateDescriptorSets=vkAllocateDescriptorSets;
    vk::api.UpdateDescriptorSets=vkUpdateDescriptorSets;
    vk::api.CreateShaderModule=vkCreateShaderModule;
    vk::api.DestroyShaderModule=vkDestroyShaderModule;
    vk::api.CmdBindPipeline=vkCmdBindPipeline;
    vk::api.CmdBindIndexBuffer=vkCmdBindIndexBuffer;
    vk::api.CmdBindVertexBuffers=vkCmdBindVertexBuffers;
    vk::api.CmdBindDescriptorSets=vkCmdBindDescriptorSets;
}

void run(Device &dev,const ReplayCode &code) {
    const auto cmd=dev.cmd;
    vk::Recording recording;
    std::weak_ptr<Resources> witness;
    std::weak_ptr<ttl::LayerFrame> held;
    std::unique_ptr<ttl::Compositor> compositor;
    std::array<Ticket,2> tickets;
    auto layers=std::make_unique<ttl::LayerPool>(dev.d,vkGetDeviceProcAddr,dev.memory,64ull<<20);
    auto cache=std::make_unique<ttl::SamplerCache>();
    {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(dev.gpu,&props);
        cache->start(dev.d,makeCopy,vkDestroySampler,props.limits.maxSamplerAllocationCount);
        auto r=std::make_shared<Resources>();
        r->init(dev,code,*cache);
        witness=r;
        vk::DescriptorState registry;
        ttl::ReplayOwners context{*cache,registry,vk::api};
        auto ledger=provision(dev,r,*cache,registry);
        const auto tile=ttl::Tile::plan(extent,{{0,0},extent},{0,0,4,2,0,1},props.limits);
        CHECK(tile);
        auto frame=layers->beginTiled(1,*tile);
        VK(frame->reserve(2));
        held=frame;
        VK(ttl::Compositor::create(compositor,dev.d,vkGetDeviceProcAddr,r->pass,0,code.compose));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cmd,&bi));
        r->images.upload(cmd);
        // Finish the original draw before destroying its Vulkan objects.
        for (U i=0;i<2;++i) {
            Game reference(code,i!=0);
            reference.build(*r);
            reference.originalPass(*r,cmd);
        }
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo reference{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        reference.commandBufferCount=1;reference.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(dev.queue,1,&reference,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(dev.queue));
        VK(vkResetCommandPool(dev.d,dev.pool,0));
        CHECK(!samplerCopies);
        VK(vkBeginCommandBuffer(cmd,&bi));
        for (U i=0;i<2;++i) tickets[i]=enqueue(recording,code,r,ledger,frame,i,context);
        CHECK(samplerCopies==2 && recording.descriptors.size()==3);
        cache->reload();
        r->dropSources(*cache);
        registry.sets.clear();
    }
    // Both source passes are over. All CPU builders and the ledger are gone.
    CHECK(!witness.expired() && !held.expired());
    for (U i=0;i<2;++i) {
        auto replay=tickets[i].lock();
        CHECK(replay && replay->record(VK_NULL_HANDLE,recording,vk::api)==VK_ERROR_INITIALIZATION_FAILED);
        CHECK(replay->record(cmd,{},vk::api)==VK_ERROR_INITIALIZATION_FAILED);
        VK(replay->record(cmd,recording,vk::api));
        const auto r=witness.lock();
        r->begin(cmd,2+i);
        VK(held.lock()->compose(*compositor,cmd,r->pool,{r->images.depths.views.back(),Images::depthLayout}));
        vkCmdEndRenderPass(cmd);
    }
    witness.lock()->images.download(cmd);
    VK(vkEndCommandBuffer(cmd));
    recording.pins.emplace_back(std::move(compositor));
    layers.reset();
    CHECK(!witness.expired() && !held.expired());
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(dev.queue,1,&submit,VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(dev.queue));
    ReplayData::verify(witness.lock()->images.read());
    VK(vkResetCommandPool(dev.d,dev.pool,0));
    const auto extraPool=witness.lock()->pool;
    for (auto pool:recording.descriptors) if (pool!=extraPool) vkDestroyDescriptorPool(dev.d,pool,nullptr);
    recording.pages.clear();recording.descriptors.clear();recording.pins.clear();
    cache->close();
    CHECK(witness.expired() && held.expired() && tickets[0].expired() && tickets[1].expired());
    std::cout<<"sourcePoolGone=1 privateSets=4 privateSamplers="<<samplerCopies<<" allReplayOwnersReleased=1\n";
}
}

int main(int argc,char **argv) {
    try {
        using namespace ttl_test;
        ReplayCode code;
        code.compile();
        inputChecks(code);
        samplerChecks();
        batch::checkOracle();
        std::cout<<"Original, native lit and input policy checks passed\n";
        if (argc==2 && std::string_view(argv[1])=="--cpu") return 0;
        if (argc!=2 || std::string_view(argv[1])!="--gpu") return 77;
        Diagnostics diagnostics;
        {
            Device dev;
            dev.open(diagnostics);
            installDispatch();
            run(dev,code);
            batch::runPrepared(dev,code,enqueue);
            batch::runLive(dev,code,false);
            batch::runLive(dev,code,true);
        }
        std::cout<<"validationErrors="<<diagnostics.errors.load()<<" warnings="<<diagnostics.warnings.load()<<'\n';
        return diagnostics.errors || diagnostics.warnings?1:0;
    } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
