#pragma once
#include "vulkan/runtime_state.h"
#include "shader/shader.h"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace luminance_fixture {
// A small screen pass reads a float target with known values. The capture
// appends its summary after the pass, then the game's own compute program
// must still be bound for a dispatch that never rebinds anything.
inline int run(VkDevice d,PFN_vkGetDeviceProcAddr get,VkQueue queue,VkCommandBufferAllocateInfo allocate,
               VkRenderPassBeginInfo pass,VkPipeline pipeline,VkDescriptorSetLayout shape,VkDescriptorSet original,auto bind) {
    using namespace ef::vk;
#define LUMA_FN(name) const auto name=reinterpret_cast<PFN_vk##name>(get(d,"vk" #name));CHECK(name)
    LUMA_FN(CreateImage);LUMA_FN(CreateImageView);LUMA_FN(DestroyImage);LUMA_FN(DestroyImageView);
    LUMA_FN(CreateBuffer);LUMA_FN(BindBufferMemory);LUMA_FN(DestroyBuffer);
    LUMA_FN(AllocateCommandBuffers);LUMA_FN(BeginCommandBuffer);LUMA_FN(FreeCommandBuffers);
    LUMA_FN(CmdBeginRenderPass);LUMA_FN(CmdEndRenderPass);LUMA_FN(CmdDraw);
    LUMA_FN(AllocateDescriptorSets);LUMA_FN(UpdateDescriptorSets);LUMA_FN(DestroyDescriptorPool);
    LUMA_FN(CreateDescriptorSetLayout);LUMA_FN(DestroyDescriptorSetLayout);
    LUMA_FN(CreatePipelineLayout);LUMA_FN(DestroyPipelineLayout);LUMA_FN(DestroyPipeline);
    LUMA_FN(CmdBindPipeline);LUMA_FN(CmdBindDescriptorSets);LUMA_FN(CmdExecuteCommands);
    LUMA_FN(CreateComputePipelines);LUMA_FN(CmdDispatch);
#undef LUMA_FN
    const auto &m=rt->memory;
    const auto memory=[&](const VkMemoryRequirements &req,VkMemoryPropertyFlags wanted,VkDeviceMemory &out) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        while (ai.memoryTypeIndex<m.memoryTypeCount && (!(req.memoryTypeBits&(1u<<ai.memoryTypeIndex)) ||
               (m.memoryTypes[ai.memoryTypeIndex].propertyFlags&wanted)!=wanted)) ++ai.memoryTypeIndex;
        return ai.memoryTypeIndex<m.memoryTypeCount && vkAllocateMemory(d,&ai,nullptr,&out)==VK_SUCCESS;
    };
    constexpr auto host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr ef::u32 width=64,height=32;

    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType=VK_IMAGE_TYPE_2D;ii.extent={width,height,1};ii.mipLevels=ii.arrayLayers=1;
    ii.format=VK_FORMAT_R16G16B16A16_SFLOAT;ii.samples=VK_SAMPLE_COUNT_1_BIT;
    ii.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage scene{};
    VK(CreateImage(d,&ii,nullptr,&scene));
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(d,scene,&req);
    VkDeviceMemory sceneMemory{};
    CHECK(memory(req,0,sceneMemory));
    VK(vkBindImageMemory(d,scene,sceneMemory,0));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image=scene;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ii.format;
    vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageView sceneView{};
    VK(CreateImageView(d,&vi,nullptr,&sceneView));

    // Half floats. Sixteen rows of 0.3, eight of 1.5, six of pure red 6,
    // one of 40, then two negative texels, one infinity, one NaN and zeros.
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size=width*height*8;bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer upload{};
    VK(CreateBuffer(d,&bi,nullptr,&upload));
    vkGetBufferMemoryRequirements(d,upload,&req);
    VkDeviceMemory uploadMemory{};
    CHECK(memory(req,host,uploadMemory));
    VK(BindBufferMemory(d,upload,uploadMemory,0));
    void *mapped{};
    VK(vkMapMemory(d,uploadMemory,0,bi.size,0,&mapped));
    auto *texel=static_cast<uint16_t *>(mapped);
    for (ef::u32 y=0;y<height;++y) for (ef::u32 x=0;x<width;++x,texel+=4) {
        const uint16_t grey=y<16?0x34cd:y<24?0x3e00:y==30?0x5100:0;
        texel[0]=texel[1]=texel[2]=grey;texel[3]=0x3c00;
        if (y>=24 && y<30) texel[0]=0x4600;
        if (y==31 && x<2) {texel[0]=0xbc00;texel[1]=texel[2]=0x38cd;}
        if (y==31 && x==2) texel[0]=0x7c00;
        if (y==31 && x==3) texel[1]=0x7e00;
    }
    vkUnmapMemory(d,uploadMemory);

    // The game's own compute program writes one marker word.
    std::string error;
    // Configure first: compute programs are kept only while a capture saves them.
    const auto root=std::filesystem::path("gpu-case/hunting");
    std::ofstream(root/"ef-vulkan-hunting.ini")<<"[hunting]\nenabled=1\nluminance=1\nshaders=1\ndispatches=1\n";
    auto &hunt=rt->hunting;
    hunt.configure(root,rt->log);
    CHECK(hunt.measures() && hunt.traces_compute() && hunt.saves_shaders() && !hunt.records_dispatches());
    const auto code=ef::compile_hlsl("RWStructuredBuffer<uint> Out : register(u0);\n"
        "[numthreads(1,1,1)] void main() {Out[0]=0x5a17;}\n",VK_SHADER_STAGE_COMPUTE_BIT,error);
    CHECK(!code.empty());
    const auto io=ef::reflect(code);
    CHECK(io.bindings.size()==1 && io.bindings[0].type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    const VkDescriptorSetLayoutBinding entry{io.bindings[0].binding,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    di.bindingCount=1;di.pBindings=&entry;
    VkDescriptorSetLayout gameShape{};
    VK(CreateDescriptorSetLayout(d,&di,nullptr,&gameShape));
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount=1;li.pSetLayouts=&gameShape;
    VkPipelineLayout gameLayout{};
    VK(CreatePipelineLayout(d,&li,nullptr,&gameLayout));
    const auto module=shader(d,code);
    CHECK(module);
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main"};
    ci.layout=gameLayout;
    VkPipeline game{};
    VK(CreateComputePipelines(d,nullptr,1,&ci,nullptr,&game));
    const auto computeHash=rt->computePipelines.at(game).cs.moduleHash;
    CHECK(computeHash && rt->computePipelines.at(game).words);
    vkDestroyShaderModule(d,module,nullptr);
    bi.size=16;bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer marker{};
    VK(CreateBuffer(d,&bi,nullptr,&marker));
    vkGetBufferMemoryRequirements(d,marker,&req);
    VkDeviceMemory markerMemory{};
    CHECK(memory(req,host,markerMemory));
    VK(BindBufferMemory(d,marker,markerMemory,0));
    void *markerBytes{};
    VK(vkMapMemory(d,markerMemory,0,16,0,&markerBytes));
    std::memset(markerBytes,0,16);

    const VkDescriptorPoolSize sizes[]{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,1},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,2},{VK_DESCRIPTOR_TYPE_SAMPLER,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets=2;pi.poolSizeCount=5;pi.pPoolSizes=sizes;
    VkDescriptorPool pool{};
    VK(vkCreateDescriptorPool(d,&pi,nullptr,&pool));
    const VkDescriptorSetLayout shapes[]{shape,gameShape};
    VkDescriptorSetAllocateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    si.descriptorPool=pool;si.descriptorSetCount=2;si.pSetLayouts=shapes;
    VkDescriptorSet sets[2]{};
    VK(AllocateDescriptorSets(d,&si,sets));
    VkCopyDescriptorSet copies[3]{};
    const ef::u32 kept[]{4,5,8};
    for (ef::u32 i=0;i<3;++i) {
        copies[i].sType=VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET;
        copies[i].srcSet=original;copies[i].dstSet=sets[0];
        copies[i].srcBinding=copies[i].dstBinding=kept[i];copies[i].descriptorCount=1;
    }
    const VkDescriptorImageInfo images[]{{nullptr,sceneView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {nullptr,sceneView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    const VkDescriptorBufferInfo markerInfo{marker,0,16};
    VkWriteDescriptorSet writes[2]{{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    writes[0].dstSet=sets[0];writes[0].dstBinding=6;writes[0].descriptorCount=2;
    writes[0].descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;writes[0].pImageInfo=images;
    writes[1].dstSet=sets[1];writes[1].dstBinding=entry.binding;writes[1].descriptorCount=1;
    writes[1].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[1].pBufferInfo=&markerInfo;
    UpdateDescriptorSets(d,2,writes,3,copies);

    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    const auto submit=[&](VkCommandBuffer cmd) {
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount=1;info.pCommandBuffers=&cmd;
        return vkQueueSubmit(queue,1,&info,{})==VK_SUCCESS && vkQueueWaitIdle(queue)==VK_SUCCESS;
    };
    VkCommandBuffer setup{};
    VK(AllocateCommandBuffers(d,&allocate,&setup));
    VK(BeginCommandBuffer(setup,&begin));
    VkImageMemoryBarrier move{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    move.image=scene;move.subresourceRange=vi.subresourceRange;
    move.srcQueueFamilyIndex=move.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    move.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;move.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(setup,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&move);
    VkBufferImageCopy region{};
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent=ii.extent;
    vkCmdCopyBufferToImage(setup,upload,scene,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    move.oldLayout=move.newLayout;move.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    move.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;move.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(setup,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&move);
    VK(vkEndCommandBuffer(setup));
    CHECK(submit(setup));
    FreeCommandBuffers(d,allocate.commandPool,1,&setup);

    hunt.advance(rt->frame-1,rt->log,true,true,false);
    CHECK(hunt.records_dispatches());
    const auto log=[] {
        rt->log.flush();
        std::ifstream file("gpu-case/ef-vulkan.log");
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    for (bool run:{false,true}) {
        VkCommandBuffer cmd{};
        VK(AllocateCommandBuffers(d,&allocate,&cmd));
        VK(BeginCommandBuffer(cmd,&begin));
        CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,game);
        CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,gameLayout,0,1,&sets[1],0,nullptr);
        CmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        bind(cmd,sets[0]);
        CmdDraw(cmd,3,1,0,0);
        CmdEndRenderPass(cmd);
        CmdDispatch(cmd,1,1,1);
        VK(vkEndCommandBuffer(cmd));
        CHECK(rt->recordings.at(cmd).luminance && has_luminance_requests());
        if (run) CHECK(submit(cmd));
        // Rows appear only once the recording is retired.
        CHECK((log().find("hunt luminance ")==std::string::npos)==!run);
        FreeCommandBuffers(d,allocate.commandPool,1,&cmd);
    }
    CHECK(!has_luminance_requests());
    ef::u32 written{};
    std::memcpy(&written,markerBytes,4);
    CHECK(written==0x5a17);

    // A secondary recording inside its parent's pass cannot end that pass.
    // The recording that executes it takes the request and measures it.
    auto nested=allocate;
    nested.level=VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    VkCommandBuffer child{},parent{};
    VK(AllocateCommandBuffers(d,&nested,&child));
    VK(AllocateCommandBuffers(d,&allocate,&parent));
    VkCommandBufferInheritanceInfo inherited{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
    inherited.renderPass=pass.renderPass;inherited.framebuffer=pass.framebuffer;
    auto inside=begin;
    inside.flags|=VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    inside.pInheritanceInfo=&inherited;
    VK(BeginCommandBuffer(child,&inside));
    bind(child,sets[0]);
    CmdDraw(child,3,1,0,0);
    VK(vkEndCommandBuffer(child));
    std::memset(markerBytes,0,16);
    VK(BeginCommandBuffer(parent,&begin));
    CmdBeginRenderPass(parent,&pass,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    CmdExecuteCommands(parent,1,&child);
    CHECK(rt->recordings.at(parent).luminance);
    CmdEndRenderPass(parent);
    // Executed recordings leave compute state undefined, so the game binds again.
    CmdBindPipeline(parent,VK_PIPELINE_BIND_POINT_COMPUTE,game);
    CmdBindDescriptorSets(parent,VK_PIPELINE_BIND_POINT_COMPUTE,gameLayout,0,1,&sets[1],0,nullptr);
    CmdDispatch(parent,1,1,1);
    VK(vkEndCommandBuffer(parent));
    CHECK(submit(parent));
    FreeCommandBuffers(d,allocate.commandPool,1,&parent);
    FreeCommandBuffers(d,allocate.commandPool,1,&child);
    CHECK(!has_luminance_requests());
    std::memcpy(&written,markerBytes,4);
    CHECK(written==0x5a17);
    hunt.advance(rt->frame,rt->log,true,false,false);
    const auto rows=log();
    const auto adopted=rows.find(" parent=");
    CHECK(adopted!=rows.npos && rows.find(" texels=2048 lumaBelow=60 ",adopted)<rows.find('\n',adopted));
    CHECK(rows.find(" skipped=unadopted")==rows.npos && rows.find(" skipped=parent")==rows.npos);
    CHECK(rows.find(" slot=pst0.6 image=i")!=rows.npos && rows.find("/64x32/10/0/0/")!=rows.npos);
    CHECK(rows.find(" skipped=discarded\n")!=rows.npos);
    CHECK(rows.find(" texels=2048 lumaBelow=60 lumaAbove=0 channelBelow=60 channelAbove=0 negative=2 nonfinite=2"
                    " alphaZero=0 alphaOne=2048 top=40"
                    " luma=20:1024,2,0,0,384,512,0,0,0,0,0,0,0,0,64"
                    " channel=20:1024,0,2,0,0,512,0,0,0,384,0,0,0,0,64\n")!=rows.npos);
    // Both sampled bindings name one view. It is measured once per pass.
    CHECK(rows.find(" slot=pst0.7 ")==rows.npos);
    std::ostringstream name;
    name<<std::hex<<std::setfill('0')<<std::setw(16)<<rt->pipelines.at(pipeline).ps.moduleHash<<".frag.spv";
    CHECK(std::filesystem::file_size("gpu-case/ShaderCache/EF-Vulkan-Libs/hunting/"+name.str())>20);

    // The game's dispatches appear in recording order with their writable buffer.
    // The runtime's own summary dispatches are not game work and stay out.
    std::ostringstream program,binding;
    program<<std::hex<<std::setfill('0')<<std::setw(16)<<computeHash;
    binding<<" cs="<<std::hex<<rt->computePipelines.at(game).cs.fingerprint<<std::dec<<" csHash="<<program.str()
           <<" csw0."<<entry.binding<<"=b";
    size_t dispatches=0;
    for (auto at=rows.find("hunt dispatch after=");at!=rows.npos;at=rows.find("hunt dispatch after=",at+1)) {
        const auto row=rows.substr(at,rows.find('\n',at)-at);
        CHECK(row.find(" kind=direct groups=1x1x1 recording=")!=row.npos && row.find(binding.str())!=row.npos &&
              row.ends_with("/0/16") && row.find("bindings=")==row.npos);
        ++dispatches;
    }
    CHECK(dispatches==3 && rows.find(" computed=3 computeDropped=0 transfers=0\n")!=rows.npos);
    CHECK(std::filesystem::file_size("gpu-case/ShaderCache/EF-Vulkan-Libs/hunting/"+program.str()+".comp.spv")>20);
    hunt.configure(root/"none",rt->log);
    CHECK(!hunt.traces_compute() && !hunt.records_dispatches());

    vkUnmapMemory(d,markerMemory);
    DestroyPipeline(d,game,nullptr);
    DestroyPipelineLayout(d,gameLayout,nullptr);
    DestroyDescriptorPool(d,pool,nullptr);
    DestroyDescriptorSetLayout(d,gameShape,nullptr);
    DestroyBuffer(d,marker,nullptr);DestroyBuffer(d,upload,nullptr);
    DestroyImageView(d,sceneView,nullptr);DestroyImage(d,scene,nullptr);
    for (auto block:{markerMemory,uploadMemory,sceneMemory}) vkFreeMemory(d,block,nullptr);
    std::cout<<"Luminance summary: one float target per pass, discarded recording reported, "
               "secondary recording adopted, compute bindings restored, dispatches recorded\n";
    return 0;
}
}
