#pragma once
#include "reserve_dispatch.h"
#include "vulkan/draw/restore_gate.h"

namespace reserve_test {
enum class Raster { ViewCount, ClipCount, Fixed };

// All expected values are the game's current bindings, independently of the
// replay ticket. Callbacks count only the tail after leaving the composite pass.
struct Tail {
    VkCommandBuffer cmd{};
    VkPipeline pipeline{};
    VkPipelineLayout layout{};
    std::array<VkDescriptorSet,2> sets{};
    VkBuffer ib{},vb0{},vb2{};
    VkViewport viewport{5,11,16,-8,.125f,.875f};
    VkRect2D scissor{{2,4},{8,7}};
    Raster mode{};
    U step{};
    bool dynamic() const {return mode!=Raster::Fixed;}
    bool check(VkCommandBuffer c,U ordinal) {
        ++spy.commands;
        if (!spy.leave) return false;
        spy.exact&=cmd==c && step++==ordinal && spy.enter==1 && spy.leave==1;
        return true;
    }
};
inline Tail tail;
inline void VKAPI_CALL pipeline(VkCommandBuffer c,VkPipelineBindPoint point,VkPipeline p) {
    if (tail.check(c,0)) spy.exact&=point==VK_PIPELINE_BIND_POINT_GRAPHICS && p==tail.pipeline;
}
inline void VKAPI_CALL sets(VkCommandBuffer c,VkPipelineBindPoint point,VkPipelineLayout l,U first,
                           U n,const VkDescriptorSet *items,U count,const U *offsets) {
    if (!tail.check(c,first+1)) return;
    spy.exact&=point==VK_PIPELINE_BIND_POINT_GRAPHICS && l==tail.layout && first<2 && n==1 &&
        items && items[0]==tail.sets[first] && offsets &&
        (first?(count==1 && offsets[0]==768):(count==2 && offsets[0]==256 && offsets[1]==512));
}
inline void VKAPI_CALL index(VkCommandBuffer c,VkBuffer b,VkDeviceSize off,VkIndexType type) {
    if (tail.check(c,3)) spy.exact&=!tail.dynamic() && b==tail.ib && off==12 && type==VK_INDEX_TYPE_UINT32;
}
inline void VKAPI_CALL index2(VkCommandBuffer c,VkBuffer b,VkDeviceSize off,VkDeviceSize size,VkIndexType type) {
    if (tail.check(c,3)) spy.exact&=tail.dynamic() && b==tail.ib && off==12 && size==124 && type==VK_INDEX_TYPE_UINT16;
}
inline void VKAPI_CALL vertex(VkCommandBuffer c,U slot,U n,const VkBuffer *b,const VkDeviceSize *off) {
    if (tail.check(c,5)) spy.exact&=!tail.dynamic() && slot==2 && n==1 && *b==tail.vb2 && *off==32;
}
inline void VKAPI_CALL vertex2(VkCommandBuffer c,U slot,U n,const VkBuffer *b,const VkDeviceSize *off,
                              const VkDeviceSize *size,const VkDeviceSize *stride) {
    if (!tail.check(c,slot?5:4)) return;
    spy.exact&=n==1 && (slot?(slot==2 && *b==tail.vb2 && *off==32 && !size):
        (*b==tail.vb0 && *off==16 && size && *size==256));
    spy.exact&=tail.dynamic()?(stride && *stride==(slot?8u:20u)):!stride;
}
inline void viewport(VkCommandBuffer c,U first,U n,const VkViewport *v,bool count) {
    if (tail.check(c,6)) spy.exact&=tail.dynamic() && count==(tail.mode==Raster::ViewCount) &&
        !first && n==1 && std::memcmp(v,&tail.viewport,sizeof(*v))==0;
}
inline void scissor(VkCommandBuffer c,U first,U n,const VkRect2D *r,bool count) {
    if (tail.check(c,7)) spy.exact&=tail.dynamic() && count==(tail.mode==Raster::ClipCount) &&
        !first && n==1 && std::memcmp(r,&tail.scissor,sizeof(*r))==0;
}
inline void VKAPI_CALL view(VkCommandBuffer c,U i,U n,const VkViewport *v) {viewport(c,i,n,v,false);}
inline void VKAPI_CALL views(VkCommandBuffer c,U n,const VkViewport *v) {viewport(c,0,n,v,true);}
inline void VKAPI_CALL clip(VkCommandBuffer c,U i,U n,const VkRect2D *r) {scissor(c,i,n,r,false);}
inline void VKAPI_CALL clips(VkCommandBuffer c,U n,const VkRect2D *r) {scissor(c,0,n,r,true);}

inline vk::RestorePipeline inspect(Raster mode,VkDynamicState extra=VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology=mode==Raster::Fixed?VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo screen{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    screen.viewportCount=mode==Raster::ViewCount?0:1;screen.scissorCount=mode==Raster::ClipCount?0:1;
    screen.pViewports=&tail.viewport;screen.pScissors=&tail.scissor;
    VkDynamicState states[]={mode==Raster::ViewCount?VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT:VK_DYNAMIC_STATE_VIEWPORT,
        mode==Raster::ClipCount?VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT:VK_DYNAMIC_STATE_SCISSOR,extra};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount=3;dyn.pDynamicStates=states;
    VkVertexInputBindingDescription bindings[]={{0,20,VK_VERTEX_INPUT_RATE_VERTEX},{2,8,VK_VERTEX_INPUT_RATE_INSTANCE}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    // A full-screen copy can consume no vertex attributes. Replay still
    // overwrites earlier bindings which the following draw may reuse.
    input.vertexBindingDescriptionCount=mode==Raster::Fixed?0u:2u;input.pVertexBindingDescriptions=bindings;
    VkGraphicsPipelineCreateInfo p{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    p.stageCount=2;p.pStages=stages;p.pInputAssemblyState=&assembly;p.pVertexInputState=&input;
    p.pViewportState=&screen;p.pRasterizationState=&raster;
    if (mode!=Raster::Fixed) p.pDynamicState=&dyn;
    return vk::RestorePipeline::inspect(p,17);
}

struct RestoreFixture {
    std::unordered_map<VkCommandBuffer,vk::Recording> recordings;
    std::unordered_map<VkCommandBuffer,vk::CommandState> commands;
    std::unordered_map<VkPipeline,vk::GraphicsPipeline> pipelines;
    vk::DescriptorState descriptors;
    std::unordered_map<VkBuffer,vk::Region> buffers;
    VkBuffer cb{};
    ttl::LiveBindings live() {return {recordings,commands,pipelines,descriptors,buffers,256,128};}
    VkBuffer buffer(bool isIndex=false) {
        auto b=spy.handle<VkBuffer>();
        auto &r=buffers[b];
        r.memory=spy.handle<VkDeviceMemory>();r.index=isIndex;r.size=4096;r.serial=100+buffers.size();
        return b;
    }
    void setup(VkCommandBuffer cmd,VkDevice device,Raster mode) {
        auto &api=vk::api;
        api.CmdBindPipeline=pipeline;api.CmdBindDescriptorSets=sets;
        api.CmdBindVertexBuffers=vertex;api.CmdBindIndexBuffer=index;
        tail={};tail.cmd=cmd;tail.mode=mode;
        auto &s=commands[cmd];
        tail.pipeline=s.pipeline=spy.handle<VkPipeline>();
        auto &g=pipelines[s.pipeline];
        g.restore=inspect(mode);CHECK(g.restore.serial);
        g.raster=g.restore.raster;g.dynamicStride=g.restore.stride;
        auto &t=s.restore;
        t.epoch=7;t.bind(g.restore);
        g.layout=std::make_shared<vk::PipelineLayout>();
        auto &l=*g.layout;
        l.d=device;tail.layout=l.layout=spy.handle<VkPipelineLayout>();
        l.extended=spy.handle<VkPipelineLayout>();
        l.restoreSets=2;t.layout=l.restoreId=29;
        cb=buffer();
        for (U i=0;i<2;++i) {
            auto &use=s.sets[i];
            tail.sets[i]=use.set=spy.handle<VkDescriptorSet>();
            if (i) use.offsets={768};else use.offsets={256,512};
            auto &set=descriptors.sets[use.set];
            set.pool=spy.handle<VkDescriptorPool>();t.versions[i]=set.version=42+i;
            auto shape=std::make_shared<vk::SetShape>();
            set.shape=l.replayShapes[i]=shape;
            shape->device=device;shape->replayBindings=true;shape->dynamicCount=i?1u:2u;
            shape->bindings.push_back({5,i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,shape->dynamicCount,0,0});
            for (U j=0;j<shape->dynamicCount;++j) {
                auto &v=set.values[j];v.buffer={cb,256,128};v.bufferStamp=buffers.at(cb).serial;
            }
        }
        tail.ib=buffer(true);s.ib={tail.ib,12};t.index=buffers.at(tail.ib).serial;
        s.type=tail.dynamic()?VK_INDEX_TYPE_UINT16:VK_INDEX_TYPE_UINT32;
        if (tail.dynamic()) {t.index2=true;s.bindIndex2=index2;s.indexSize=124;}
        tail.vb0=buffer();tail.vb2=buffer();
        s.vb[0]={tail.vb0,16};s.vb[2]={tail.vb2,32};s.sized[0]=true;s.sizes[0]=256;
        t.vertices[0]=buffers.at(tail.vb0).serial;t.vertices[2]=buffers.at(tail.vb2).serial;
        s.bindVertices2=vertex2;
        if (!tail.dynamic()) return;
        t.strides=5;s.dynamicStride[0]=s.dynamicStride[2]=true;s.strides[0]=20;s.strides[2]=8;
        s.raster.viewport.set(0,1,&tail.viewport,mode==Raster::ViewCount);
        s.raster.scissor.set(0,1,&tail.scissor,mode==Raster::ClipCount);
        if (mode==Raster::ViewCount) {t.viewportCount=views;t.scissor=clip;}
        else {t.viewport=view;t.scissorCount=clips;}
    }
    void verify() const {CHECK(spy.exact && tail.step==(tail.dynamic()?8u:6u));}
};
}
