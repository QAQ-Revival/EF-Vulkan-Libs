#pragma once
#include "replay_resources.h"

namespace ttl_test {
// All pointer members in this builder refer to its own short-lived arrays.
// The replay must outlive the builder, command state and PipelineSnapshot.
struct Game {
    vk::CommandState state;
    vk::GraphicsPipeline graphics;
    vk::BatchDraw batch;
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkVertexInputBindingDescription bindings[3]{};
    VkVertexInputAttributeDescription attrs[3]{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkViewport viewport{0,0,4,2,0,1};
    VkRect2D scissor{{0,0},extent};
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState rgba{};
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dynamicStates[2]{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};

    Game(const ReplayCode &code,bool wide) {
        graphics.vs=reflect(code.vertex);graphics.ps=reflect(code.original);
        bindings[0]={0,wide?16u:20u,VK_VERTEX_INPUT_RATE_VERTEX};
        bindings[1]=wide?VkVertexInputBindingDescription{1,8,VK_VERTEX_INPUT_RATE_VERTEX}:
                         VkVertexInputBindingDescription{2,4,VK_VERTEX_INPUT_RATE_VERTEX};
        bindings[2]={2,4,VK_VERTEX_INPUT_RATE_VERTEX};
        attrs[0]={0,0,VK_FORMAT_R32G32B32_SFLOAT,wide?4u:0u};
        attrs[1]={1,wide?1u:0u,VK_FORMAT_R32G32_SFLOAT,wide?0u:12u};
        attrs[2]={2,2,VK_FORMAT_R8G8B8A8_UINT,0};
        input.vertexBindingDescriptionCount=wide?3:2;input.pVertexBindingDescriptions=bindings;
        input.vertexAttributeDescriptionCount=3;input.pVertexAttributeDescriptions=attrs;
        for (U j=0;j<input.vertexBindingDescriptionCount;++j) {
            const auto &b=bindings[j];
            graphics.perVertex[b.binding]=true;
            graphics.stride[b.binding]=b.stride;
        }
        graphics.blendOffset=0;
        stages[0]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,
                   reinterpret_cast<VkShaderModule>(1),"main"};
        stages[1]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,
                   reinterpret_cast<VkShaderModule>(2),"main"};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        vp.viewportCount=vp.scissorCount=1;vp.pViewports=&viewport;vp.pScissors=&scissor;
        raster.lineWidth=1;raster.frontFace=VK_FRONT_FACE_CLOCKWISE;
        samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        rgba.colorWriteMask=15;
        blend.attachmentCount=1;blend.pAttachments=&rgba;
        info.stageCount=2;info.pStages=stages;info.pVertexInputState=&input;
        info.pInputAssemblyState=&ia;info.pViewportState=&vp;info.pRasterizationState=&raster;
        info.pMultisampleState=&samples;info.pColorBlendState=&blend;
        info.renderPass=reinterpret_cast<VkRenderPass>(1);
        batch.wide=wide;
        batch.draw={3,3,1};batch.maxVertex=3;batch.instances=1;batch.start=wide?5:2;
    }

    void build(Resources &r) {
        const U i=batch.wide?1:0;
        if (i) {
            dynamic.dynamicStateCount=2;dynamic.pDynamicStates=dynamicStates;
            info.pDynamicState=&dynamic;
            state.raster.viewport.set(0,1,&viewport,false);
            state.raster.scissor.set(0,1,&scissor,false);
        }
        graphics.layout=r.layout;
        stages[0].module=r.vs;stages[1].module=r.ps;
        info.renderPass=r.pass;info.layout=r.layout->layout;
        graphics.recipe=std::make_shared<vk::PipelineRecipe>();
        CHECK(graphics.recipe->snapshot.capture(info,r.pass,true,false));
        VK(vkCreateGraphicsPipelines(r.d,VK_NULL_HANDLE,1,&info,nullptr,&r.originals[i]));
        state.pipeline=r.originals[i];
        // Independent reference pipeline uses the actual effective attributes.
        if (i) {bindings[2].stride=8;attrs[2].format=VK_FORMAT_R16G16B16A16_UINT;}
        stages[1].module=r.lit;info.layout=r.layout->extended;
        VK(vkCreateGraphicsPipelines(r.d,VK_NULL_HANDLE,1,&info,nullptr,&r.effective[i]));
        batch.pipeline=graphics.masked.pipeline[i][0]=r.effective[i];
        graphics.masked.mode=FragmentMode::MaskedGlow;
        batch.extra=r.sets[3+i];
        state.ib={r.data,offsetof(ReplayData,ib16)};state.type=VK_INDEX_TYPE_UINT16;
        state.vb[0]={r.data,offsetof(ReplayData,packed)};
        state.vb[2]={r.data,offsetof(ReplayData,narrow)};
        state.sets[0]={r.sets[0],{256u*(1+i)}};
        state.sets[1]={r.sets[1],{768}};
        if (i) {
            state.vb[1]={r.data,offsetof(ReplayData,uv)};
            batch.vb[0]={r.data,offsetof(ReplayData,positions)};
            batch.vb[2]={r.data,offsetof(ReplayData,wide)};
            batch.ib={r.data,offsetof(ReplayData,ib32)};batch.type=VK_INDEX_TYPE_UINT32;
            batch.sets.push_back({1,r.sets[1],r.sets[2],{0}});
        }
    }

    void originalPass(Resources &r,VkCommandBuffer cmd) const {
        const U i=batch.wide?1:0;
        r.begin(cmd,i);
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,r.effective[i]);
        const VkDescriptorSet reference[]={r.sets[0],r.sets[i?2:1],r.sets[3+i]};
        if (i) {
            vkCmdSetViewport(cmd,0,1,&viewport);
            vkCmdSetScissor(cmd,0,1,&scissor);
        }
        const U offsets[]={i?512u:256u,i?0u:768u};
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,r.layout->extended,0,3,reference,2,offsets);
        const VkDeviceSize pos=i?offsetof(ReplayData,positions):offsetof(ReplayData,packed);
        const VkDeviceSize uv=offsetof(ReplayData,uv);
        const VkDeviceSize indices=i?offsetof(ReplayData,wide):offsetof(ReplayData,narrow);
        vkCmdBindVertexBuffers(cmd,0,1,&r.data,&pos);
        if (i) vkCmdBindVertexBuffers(cmd,1,1,&r.data,&uv);
        vkCmdBindVertexBuffers(cmd,2,1,&r.data,&indices);
        vkCmdBindIndexBuffer(cmd,r.data,i?offsetof(ReplayData,ib32):offsetof(ReplayData,ib16),
                             i?VK_INDEX_TYPE_UINT32:VK_INDEX_TYPE_UINT16);
        vkCmdDrawIndexed(cmd,3,1,3,1,i?5:2);
        vkCmdEndRenderPass(cmd);
    }
};

inline void inputChecks(const ReplayCode &code) {
    Game game(code,true);
    auto resolve=[&] {
        vk::PipelineSnapshot snapshot;
        if (!snapshot.capture(game.info,game.info.renderPass,true,false)) return false;
        return ttl::ReplayInput::from(snapshot,game.graphics,game.state,game.batch).has_value();
    };
    CHECK(!resolve()); // Wide layout with no widened stream.
    game.batch.vb[2].buffer=reinterpret_cast<VkBuffer>(1);
    CHECK(resolve());
    U word=1;
    VkSpecializationMapEntry unknown{73,0,sizeof(word)};
    VkSpecializationInfo specialization{1,&unknown,sizeof(word),&word};
    game.stages[0].pSpecializationInfo=&specialization;
    CHECK(!resolve());
    game.stages[0].pSpecializationInfo=nullptr;
    VkDynamicState state=VK_DYNAMIC_STATE_SCISSOR;
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount=1;dynamic.pDynamicStates=&state;
    game.info.pDynamicState=&dynamic;
    CHECK(!resolve());
    auto &raster=game.state.raster;
    raster.scissor.set(0,1,&game.scissor,false);
    CHECK(resolve());
    raster.bind({});
    CHECK(!resolve());
    state=VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT;
    game.vp.viewportCount=0;
    raster.viewport.set(0,1,&game.viewport,false);
    CHECK(!resolve());
    raster.viewport.set(0,1,&game.viewport,true);
    CHECK(resolve());
    VkViewport inverted{0,2,4,-2,0,1};
    raster.viewport.set(0,1,&inverted,true);
    CHECK(resolve());
    raster.viewport.set(0,2,&inverted,true);
    CHECK(!resolve());
    game.vp.viewportCount=1;
    state=VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE;
    game.graphics.dynamicStride=true;
    CHECK(!resolve());
    for (U i=0;i<3;++i) {
        game.state.dynamicStride[i]=true;
        game.state.strides[i]=game.graphics.stride[i];
    }
    CHECK(!resolve()); // The old 4-byte stride cannot carry R16G16B16A16.
    game.batch.stride[2]=8;
    CHECK(resolve());
    game.graphics.blendOffset=4;
    CHECK(!resolve());
}
}
