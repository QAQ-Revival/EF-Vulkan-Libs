#include "capture_internal.h"

namespace ef::ttl {
namespace {
bool valid(Sample image) {
    return image.view && (image.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
                          image.layout==VK_IMAGE_LAYOUT_GENERAL);
}
bool valid(const CaptureDraw &draw) {
    return draw.count && draw.instances && draw.params.buffer && draw.params.range>=sizeof(MaskParams) &&
           valid(draw.mask) && valid(draw.cutout);
}
bool valid(const VkPipelineShaderStageCreateInfo &s,VkShaderStageFlagBits stage) {
    return s.sType==VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO && s.stage==stage &&
           s.module && s.pName;
}
}

struct Capture::State {
    std::shared_ptr<CaptureDevice> api;
    VkPipelineLayout layout{};
    VkDescriptorSetLayout extras{};
    std::uint32_t slot{};
    bool tileSafe{};
    VkPipeline variants[2][2]{}; // front / back, RGB / alpha
    ~State() {
        for (auto &face:variants) for (auto pipeline:face)
            if (pipeline) api->DestroyPipeline(api->d,pipeline,nullptr);
    }

    VkResult build(const CaptureRecipe &recipe,VkRenderPass pass,VkShaderModule opacity,VkPipelineCache cache) {
        VkPipelineShaderStageCreateInfo stages[]{recipe.vertex,recipe.lit};
        VkPipelineInputAssemblyStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        input.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount=vp.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.lineWidth=1;raster.frontFace=recipe.front;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo z{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        z.depthTestEnable=VK_TRUE;
        VkPipelineColorBlendAttachmentState write[2]{};
        VkPipelineColorBlendStateCreateInfo color{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        color.attachmentCount=2;color.pAttachments=write;
        constexpr VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount=std::size(states);dynamic.pDynamicStates=states;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount=2;info.pStages=stages;info.pVertexInputState=&recipe.input;info.pInputAssemblyState=&input;
        info.pRasterizationState=&raster;info.pViewportState=&vp;info.pMultisampleState=&ms;
        info.pDepthStencilState=&z;info.pColorBlendState=&color;info.pDynamicState=&dynamic;
        info.layout=layout;info.renderPass=pass;
        for (unsigned phase=0;phase<2;++phase) {
            if (phase==1) {
                stages[1]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
                stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=opacity;stages[1].pName="main";
            }
            z.depthWriteEnable=phase==0;
            z.depthCompareOp=phase?VK_COMPARE_OP_EQUAL:VK_COMPARE_OP_GREATER_OR_EQUAL;
            for (auto &a:write) a.colorWriteMask=phase?VK_COLOR_COMPONENT_A_BIT:
                (VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT);
            for (unsigned face=0;face<2;++face) {
                raster.cullMode=face?VK_CULL_MODE_FRONT_BIT:VK_CULL_MODE_BACK_BIT;
                auto result=api->CreateGraphicsPipelines(api->d,cache,1,&info,nullptr,&variants[face][phase]);
                if (result!=VK_SUCCESS) return result;
            }
        }
        return VK_SUCCESS;
    }

    VkResult parameters(VkDescriptorPool pool,const CaptureDraw &draw,VkDescriptorSet &set) const {
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&extras;
        auto result=api->AllocateDescriptorSets(api->d,&alloc,&set);
        if (result!=VK_SUCCESS) return result;
        if (!set) return VK_ERROR_INITIALIZATION_FAILED;
        const VkDescriptorImageInfo images[]{
            {VK_NULL_HANDLE,draw.mask.view,draw.mask.layout},
            {VK_NULL_HANDLE,draw.cutout.view,draw.cutout.layout}
        };
        VkWriteDescriptorSet writes[3]{};
        for (std::uint32_t i=0;i<std::size(writes);++i) {
            auto &w=writes[i];
            w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=set;w.dstBinding=i;w.descriptorCount=1;
            w.descriptorType=i?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            if (i) w.pImageInfo=&images[i-1];else w.pBufferInfo=&draw.params;
        }
        api->UpdateDescriptorSets(api->d,std::size(writes),writes,0,nullptr);
        return VK_SUCCESS;
    }
};

Capture::Capture()=default;
Capture::~Capture()=default;

VkResult Capture::create(const Layer &compatible,const CaptureRecipe &recipe,
                         const MaskCode &mask,VkPipelineCache cache) {
    if (state || !compatible.state || mask.words.empty() || !recipe.extras || !recipe.layout ||
        !valid(recipe.vertex,VK_SHADER_STAGE_VERTEX_BIT) || !valid(recipe.lit,VK_SHADER_STAGE_FRAGMENT_BIT) ||
        recipe.input.sType!=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO)
        return VK_ERROR_INITIALIZATION_FAILED;
    auto next=std::make_unique<State>();
    next->api=compatible.state->api;
    next->layout=recipe.layout;next->extras=recipe.extras;next->slot=mask.set;
    const auto &api=*next->api;
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.pCode=mask.words.data();info.codeSize=mask.words.size()*sizeof(mask.words[0]);
    VkShaderModule opacity{};
    auto result=api.CreateShaderModule(api.d,&info,nullptr,&opacity);
    if (result!=VK_SUCCESS) return result;
    result=next->build(recipe,compatible.state->pass,opacity,cache);
    api.DestroyShaderModule(api.d,opacity,nullptr);
    if (result==VK_SUCCESS) state=std::move(next);
    return result;
}

VkResult Capture::record(VkCommandBuffer cmd,VkDescriptorPool pool,
                         const Layer &output,const CaptureDraw &draw) const {
    return recordLayer(cmd,pool,output,draw,false);
}

VkResult Capture::createTiled(const Layer &compatible,CaptureRecipe recipe,const MaskCode &mask,
                              std::span<const std::uint32_t> lit,VkPipelineCache cache) {
    if (state || !compatible.state || recipe.lit.module || recipe.lit.pNext || recipe.lit.pSpecializationInfo ||
        recipe.lit.flags || recipe.lit.pName) return VK_ERROR_INITIALIZATION_FAILED;
    if (checkLit(lit)!=ScreenUse::Independent) return VK_ERROR_FEATURE_NOT_PRESENT;
    const auto &api=*compatible.state->api;
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.codeSize=lit.size_bytes();module.pCode=lit.data();
    VkShaderModule fs{};
    auto rc=api.CreateShaderModule(api.d,&module,nullptr,&fs);
    if (rc!=VK_SUCCESS) return rc;
    recipe.lit={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main"};
    rc=create(compatible,recipe,mask,cache);
    api.DestroyShaderModule(api.d,fs,nullptr);
    if (rc==VK_SUCCESS) state->tileSafe=true;
    return rc;
}

bool Capture::acceptsTile(const Tile &tile,const CaptureDraw &draw) const {
    return state && state->tileSafe && draw.flipViewport==tile.flipped();
}

bool Capture::validDraw(VkCommandBuffer cmd,VkDescriptorPool pool,const CaptureDraw &draw) const {
    return state && cmd && pool && valid(draw);
}

bool Capture::ready(VkDevice device,const CaptureDraw &draw,const Tile *tile) const noexcept {
    if (!state || !state->api || state->api->d!=device || !state->layout || !state->extras ||
        !state->api->CmdSetViewport || !state->api->CmdSetScissor ||
        (tile && !acceptsTile(*tile,draw)) || !valid(draw))
        return false;
    for (const auto &face:state->variants) for (auto pipeline:face) if (!pipeline) return false;
    return true;
}

VkResult Capture::prepareMask(VkDescriptorPool pool,const CaptureDraw &draw,VkDescriptorSet &set) const {
    return state->parameters(pool,draw,set);
}

VkResult Capture::recordLayer(VkCommandBuffer cmd,VkDescriptorPool pool,const Layer &output,
                              const CaptureDraw &draw,bool load,const Tile *tile,const Layer *archive) const {
    if (!validDraw(cmd,pool,draw) || !output.state || state->api->d!=output.state->api->d ||
        (load && !output.state->keep)) return VK_ERROR_INITIALIZATION_FAILED;
    VkDescriptorSet opacity{};
    auto result=prepareMask(pool,draw,opacity);
    if (result!=VK_SUCCESS) return result;
    emit(cmd,opacity,output,draw,load,tile,archive);
    return VK_SUCCESS;
}

void Capture::emit(VkCommandBuffer cmd,VkDescriptorSet opacity,const Layer &output,
                   const CaptureDraw &draw,bool load,const Tile *tile,const Layer *archive) const noexcept {
    if (archive) output.archive(cmd,*archive,tile->storage());
    const auto &api=*state->api;
    const auto &target=*output.state;
    const auto h=float(target.extent.height);
    const auto vp=tile?tile->viewport():
        VkViewport{0,draw.flipViewport?h:0.f,float(target.extent.width),draw.flipViewport?-h:h,0,1};
    const VkClearValue clear[2]{}; // Zero coverage and reversed-Z far plane.
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=load?target.keep:target.pass;
    begin.renderArea=tile?tile->storage():VkRect2D{{0,0},target.extent};
    if (!load) {begin.clearValueCount=2;begin.pClearValues=clear;}
    for (unsigned face:{1u,0u}) {
        begin.framebuffer=target.targets[face];
        api.CmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
        api.CmdSetViewport(cmd,0,1,&vp);
        api.CmdSetScissor(cmd,0,1,&begin.renderArea);
        for (unsigned phase=0;phase<2;++phase) {
            const auto set=phase==0 && draw.litExtras?draw.litExtras:opacity;
            api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,state->variants[face][phase]);
            api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,state->layout,state->slot,1,&set,0,nullptr);
            api.CmdDrawIndexed(cmd,draw.count,draw.instances,draw.first,draw.base,draw.start);
        }
        api.CmdEndRenderPass(cmd);
    }
}
}
