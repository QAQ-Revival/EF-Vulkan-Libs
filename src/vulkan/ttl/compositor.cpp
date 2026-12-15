#include "compositor.h"
#include "shader.h"
#include "shader/shader.h"
#include <array>
#include <utility>

namespace ef::ttl {
namespace {
constexpr std::uint32_t faces=maxPairs*2;
constexpr VkDescriptorSetLayoutBinding bindings[]={
    {32,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,faces,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
    {40,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,faces,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
    {48,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}
};
struct Params {std::uint32_t pairs;std::int32_t x,y;};
static_assert(sizeof(Params)==12);
constexpr VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Params)};
constexpr VkPipelineColorBlendAttachmentState blend{
    VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_OP_ADD,
    VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
    VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT
};

bool readable(Sample src,bool depth) {
    return src.view && (src.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
        (depth && (src.layout==VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL || src.layout==VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL)) ||
        src.layout==VK_IMAGE_LAYOUT_GENERAL ||
        (depth && src.layout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL));
}

struct Dispatch {
#define TTL_CALLS(X) X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) \
    X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateGraphicsPipelines) X(DestroyPipeline) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
    X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdSetViewport) X(CmdSetScissor) X(CmdPushConstants) X(CmdDraw)
#define DECLARE(name) PFN_vk##name name{};
    TTL_CALLS(DECLARE)
#undef DECLARE
    bool load(VkDevice d,PFN_vkGetDeviceProcAddr get) {
#define LOOKUP(name) name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name)); if (!name) return false;
        TTL_CALLS(LOOKUP)
#undef LOOKUP
        return true;
    }
#undef TTL_CALLS
};
}

bool Shaders::compile(std::string &error) {
    error.clear();
    vertex=compile_hlsl(compositeSource,VK_SHADER_STAGE_VERTEX_BIT,error);
    fragment.clear();
    if (vertex.empty()) return false;
    fragment=compile_hlsl(compositeSource,VK_SHADER_STAGE_FRAGMENT_BIT,error);
    return !fragment.empty();
}

struct Compositor::State {
    Dispatch api;
    VkDevice d{};
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkRenderPass compatiblePass{};
    std::uint32_t compatibleSubpass{};
    ~State() {
        if (pipeline) api.DestroyPipeline(d,pipeline,nullptr);
        if (layout) api.DestroyPipelineLayout(d,layout,nullptr);
        if (descriptors) api.DestroyDescriptorSetLayout(d,descriptors,nullptr);
    }

    VkResult build(VkRenderPass pass,std::uint32_t subpass,const Shaders &shaders,VkPipelineCache cache) {
        VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set.bindingCount=std::size(bindings);set.pBindings=bindings;
        VkDescriptorSetLayout newSet{};
        auto result=api.CreateDescriptorSetLayout(d,&set,nullptr,&newSet);
        if (result!=VK_SUCCESS) return result;
        descriptors=newSet;
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;pl.pSetLayouts=&descriptors;
        pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&push;
        VkPipelineLayout newLayout{};
        result=api.CreatePipelineLayout(d,&pl,nullptr,&newLayout);
        if (result!=VK_SUCCESS) return result;
        layout=newLayout;
        VkPipelineShaderStageCreateInfo stages[2]{};
        auto shader=[&](auto &stage,VkShaderStageFlagBits type,const auto &words) {
            stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stage.stage=type;stage.pName="main";
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize=words.size()*sizeof(words[0]);info.pCode=words.data();
            return api.CreateShaderModule(d,&info,nullptr,&stage.module);
        };
        result=shader(stages[0],VK_SHADER_STAGE_VERTEX_BIT,shaders.vertex);
        if (result!=VK_SUCCESS) return result;
        result=shader(stages[1],VK_SHADER_STAGE_FRAGMENT_BIT,shaders.fragment);
        if (result==VK_SUCCESS) {
            VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            input.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewport.viewportCount=viewport.scissorCount=1;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.lineWidth=1; // Fill, no culling.
            VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
            VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            VkPipelineColorBlendStateCreateInfo color{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            color.attachmentCount=1;color.pAttachments=&blend;
            constexpr VkDynamicState dynamicStates[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount=std::size(dynamicStates);dynamic.pDynamicStates=dynamicStates;
            VkGraphicsPipelineCreateInfo p{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            p.stageCount=2;p.pStages=stages;p.pVertexInputState=&vertex;p.pInputAssemblyState=&input;
            p.pRasterizationState=&raster;p.pViewportState=&viewport;p.pMultisampleState=&samples;
            p.pDepthStencilState=&depth;p.pColorBlendState=&color;p.pDynamicState=&dynamic;
            p.layout=layout;p.renderPass=pass;p.subpass=subpass;
            result=api.CreateGraphicsPipelines(d,cache,1,&p,nullptr,&pipeline);
            api.DestroyShaderModule(d,stages[1].module,nullptr);
        }
        api.DestroyShaderModule(d,stages[0].module,nullptr);
        return result;
    }
};

Compositor::Compositor():state(std::make_unique<State>()) {}
Compositor::~Compositor()=default;

VkResult Compositor::create(std::unique_ptr<Compositor> &output,VkDevice device,
    PFN_vkGetDeviceProcAddr get,VkRenderPass pass,std::uint32_t subpass,
    const Shaders &shaders,VkPipelineCache cache) {
    if (output || !device || !get || !pass || shaders.vertex.empty() || shaders.fragment.empty())
        return VK_ERROR_INITIALIZATION_FAILED;
    std::unique_ptr<Compositor> compositor(new Compositor);
    auto &s=*compositor->state;
    s.d=device;s.compatiblePass=pass;s.compatibleSubpass=subpass;
    if (!s.api.load(device,get)) return VK_ERROR_INITIALIZATION_FAILED;
    auto result=s.build(pass,subpass,shaders,cache);
    if (result==VK_SUCCESS) output=std::move(compositor);
    return result;
}

VkResult Compositor::record(VkCommandBuffer cmd,VkDescriptorPool pool,VkExtent2D extent,
    std::span<const Pair> layers,Sample sceneDepth) const {
    return compose(cmd,pool,extent,layers,sceneDepth,nullptr);
}

VkResult Compositor::compose(VkCommandBuffer cmd,VkDescriptorPool pool,VkExtent2D extent,
    std::span<const Pair> layers,Sample sceneDepth,const Tile *tile) const {
    if (!cmd || !extent.width || !extent.height) return VK_ERROR_INITIALIZATION_FAILED;
    VkDescriptorSet set{};
    auto result=prepareSet(pool,layers,sceneDepth,set);
    if (result!=VK_SUCCESS) return result;
    emit(cmd,set,extent,std::uint32_t(layers.size()),tile);
    return VK_SUCCESS;
}

bool Compositor::ready(VkDevice device,VkRenderPass pass,std::uint32_t subpass,Sample depth) const noexcept {
    return state && state->d==device && pass && pass==state->compatiblePass &&
        subpass==state->compatibleSubpass && state->layout && state->descriptors && state->pipeline &&
        state->api.CmdSetViewport && state->api.CmdSetScissor && readable(depth,true);
}

VkResult Compositor::prepareSet(VkDescriptorPool pool,std::span<const Pair> layers,
                                Sample sceneDepth,VkDescriptorSet &set) const {
    if (!pool || !readable(sceneDepth,true) || layers.empty() || layers.size()>maxPairs)
        return VK_ERROR_INITIALIZATION_FAILED;
    std::array<VkDescriptorImageInfo,descriptorsPerDraw> images{};
    const auto pairs=std::uint32_t(layers.size());
    for (std::uint32_t i=0;i<faces;++i) {
        // Fully populate both arrays even on devices without partial binding.
        const auto &pair=layers[i<2*pairs ? i/2 : 0];
        const auto &face=i%2?pair.back:pair.front;
        if (!readable(face.litOpacity,false) || !readable(face.depth,true))
            return VK_ERROR_INITIALIZATION_FAILED;
        images[i]={VK_NULL_HANDLE,face.litOpacity.view,face.litOpacity.layout};
        images[faces+i]={VK_NULL_HANDLE,face.depth.view,face.depth.layout};
    }
    images.back()={VK_NULL_HANDLE,sceneDepth.view,sceneDepth.layout};
    const auto &s=*state;
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&s.descriptors;
    auto result=s.api.AllocateDescriptorSets(s.d,&alloc,&set);
    if (result!=VK_SUCCESS) return result;
    if (!set) return VK_ERROR_INITIALIZATION_FAILED;
    VkWriteDescriptorSet writes[3]{};
    for (std::uint32_t i=0;i<std::size(bindings);++i) {
        auto &w=writes[i];
        w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet=set;w.dstBinding=bindings[i].binding;
        w.descriptorCount=bindings[i].descriptorCount;w.descriptorType=bindings[i].descriptorType;
        w.pImageInfo=&images[i*faces];
    }
    s.api.UpdateDescriptorSets(s.d,std::size(writes),writes,0,nullptr);
    return VK_SUCCESS;
}

void Compositor::emit(VkCommandBuffer cmd,VkDescriptorSet set,VkExtent2D extent,
                      std::uint32_t pairs,const Tile *tile) const noexcept {
    const auto &s=*state;
    const VkViewport view{0,0,float(extent.width),float(extent.height),0,1};
    const auto rect=tile?tile->bounds():VkRect2D{{0,0},extent};
    const auto origin=tile?tile->storage().offset:VkOffset2D{};
    const Params params{pairs,origin.x,origin.y};
    s.api.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,s.pipeline);
    s.api.CmdSetViewport(cmd,0,1,&view);
    s.api.CmdSetScissor(cmd,0,1,&rect);
    s.api.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,s.layout,0,1,&set,0,nullptr);
    s.api.CmdPushConstants(cmd,s.layout,push.stageFlags,0,push.size,&params);
    s.api.CmdDraw(cmd,3,1,0,0);
}
} // namespace ef::ttl
