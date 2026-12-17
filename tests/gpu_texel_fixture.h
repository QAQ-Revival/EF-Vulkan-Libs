#pragma once
#include "vulkan/hooks.h"
#include "vulkan/draw/packet.h"
#include "vulkan/resources/texel_views.h"

// A pair of typed SRVs on unmapped device memory. A whole reference,
// a subrange and a CPU override produce different triangle areas.
struct TexelFixture {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkBufferView views[2]{};
    VkDescriptorPool pool{};
    VkDescriptorSetLayout shape{};
    VkDescriptorSet set{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    u32 from{},to{};

    int create(VkDevice d,const VkPhysicalDeviceMemoryProperties &mem,VkGraphicsPipelineCreateInfo info) {
        using namespace ef::vk;
        std::string error;
        auto vs=ef::compile_hlsl(R"(
            Buffer<float> size : register(t0);
            Buffer<float> donor : register(t1);
            float4 main(uint i:SV_VertexID):SV_Position {
                float2 p=i==0?float2(-1,-1):i==1?float2(1,-1):float2(0,1);
                return float4(p*(donor[0]>0?size[0]:0),0,1);
            }
        )",VK_SHADER_STAGE_VERTEX_BIT,error,false);
        auto ps=ef::compile_hlsl(R"(
            void main(out float4 a:SV_Target0,out float4 b:SV_Target1) { a=1; b=1; }
        )",VK_SHADER_STAGE_FRAGMENT_BIT,error,false);
        CHECK(!vs.empty() && !ps.empty());
        const auto io=ef::reflect(vs);
        CHECK(io.t.size()==2 && io.t[0].readOnly && io.t[1].readOnly);
        from=io.t[0].binding==33?0u:1u;
        to=1-from;
        CHECK(io.t[from].binding==33 && io.t[to].binding==32);

        ef::GraphicsSource program{vs,io};
        std::vector<u32> linked;
        u32 extra=0;
        CHECK(ef::link_graphics(program,io,2,linked,extra));
        auto other=io;
        other.t[to].sintImage=true;
        CHECK(!ef::link_graphics(program,other,2,linked,extra));
        other=io;other.t[to].uintImage=true;
        CHECK(!ef::link_graphics(program,other,2,linked,extra));

        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=768;bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
        VK(onCreateBuffer(d,&bi,nullptr,&buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(d,buffer,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;
        while (alloc.memoryTypeIndex<mem.memoryTypeCount && !(req.memoryTypeBits&(1u<<alloc.memoryTypeIndex)))
            ++alloc.memoryTypeIndex;
        VK(vkAllocateMemory(d,&alloc,nullptr,&memory));
        VK(onBindBufferMemory(d,buffer,memory,0));
        VkDescriptorSetLayoutBinding bindings[2]{};
        VkWriteDescriptorSet writes[2]{};
        for (u32 i=0;i<2;++i) {
            VkBufferViewCreateInfo vi{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO};
            vi.buffer=buffer;vi.offset=i*256;vi.range=i?VK_WHOLE_SIZE:256;vi.format=VK_FORMAT_R32_SFLOAT;
            VK(onCreateBufferView(d,&vi,nullptr,views+i));
            bindings[i]={32+i,VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT};
        }
        VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        si.bindingCount=2;si.pBindings=bindings;
        VK(onCreateDescriptorSetLayout(d,&si,nullptr,&shape));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,2};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=1;pi.poolSizeCount=1;pi.pPoolSizes=&size;
        VK(vkCreateDescriptorPool(d,&pi,nullptr,&pool));
        VkDescriptorSetAllocateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        di.descriptorPool=pool;di.descriptorSetCount=1;di.pSetLayouts=&shape;
        VK(onAllocateDescriptorSets(d,&di,&set));
        for (u32 i=0;i<2;++i) {
            auto &w=writes[i];
            w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=set;w.dstBinding=32+i;
            w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            w.pTexelBufferView=views+i;
        }
        onUpdateDescriptorSets(d,2,writes,0,nullptr);
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount=1;li.pSetLayouts=&shape;
        VK(onCreatePipelineLayout(d,&li,nullptr,&layout));
        VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineShaderStageCreateInfo stages[]{info.pStages[0],info.pStages[1]};
        stages[0].module=shader(d,vs);stages[1].module=shader(d,ps);
        info.pStages=stages;info.layout=layout;info.pVertexInputState=&vertex;
        VK(onCreateGraphicsPipelines(d,nullptr,1,&info,nullptr,&pipeline));
        for (const auto &s:stages) onDestroyShaderModule(d,s.module,nullptr);
        return 0;
    }
    void upload(VkCommandBuffer cmd) {
        float data[192]{};
        data[0]=1;data[64]=.5f;data[128]=.25f;
        // Use the loader directly. CPU-side tracking has no upload copy.
        vkCmdUpdateBuffer(cmd,buffer,0,sizeof(data),data);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,0,
                             1,&barrier,0,nullptr,0,nullptr);
    }
    int draw(VkCommandBuffer cmd,VkQueryPool qp,u32 query) {
        using namespace ef::vk;
        onCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        onCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
        auto &s=rt->commands.at(cmd);
        auto &g=rt->pipelines.at(pipeline);
        auto donor=binding_view(s,g,from?"vs-t1":"vs-t0");
        CHECK(donor.data && donor.data->format=="r32_float" && donor.size()==512 && donor.read().empty());
        const auto dir=std::filesystem::path("gpu-typed-case/Mods");
        std::filesystem::create_directories(dir);
        std::ofstream(dir/"typed.ini")
            <<"[ResourceScale]\ntype=Buffer\nformat=R32_FLOAT\ndata=0.75\n"
            <<"[ResourcePacked]\ntype=Buffer\nformat=R8G8B8A8_UNORM\n"
            <<"[TextureOverrideTyped]\nhash=abc12345\nmatch_index_count=3\nhandling=skip\n"
            <<"vs-t"<<to<<"=ref vs-t"<<from<<"\ndrawindexed=3,0,0\n"
            <<"vs-t"<<to<<"=ref vs-t"<<from<<"->Region(256,512)\ndrawindexed=3,0,0\n"
            <<"ResourcePacked=ref vs-t"<<from<<"\nvs-t"<<to<<"=ref ResourcePacked\ndrawindexed=3,0,0\n"
            <<"vs-t"<<to<<"=ref ResourceScale\ndrawindexed=3,0,0\n";
        ef::Scripts scripts;
        scripts.load(dir);
        ef::Input input{0xabc12345,3};
        input.resolve=[&](std::string_view name){return binding_view(s,g,name);};
        const auto result=scripts.execute(input);
        CHECK(!result.failed && result.skip && result.draws.size()==4);
        const auto &slice=result.draws[1].slots.get(ef::DrawSlots::VertexViews,to);
        CHECK(slice.offset==256 && slice.length==256 && slice.data->texelViewSerial==donor.data->texelViewSerial);
        CHECK(result.draws[2].slots.get(ef::DrawSlots::VertexViews,to).viewFormat==28);
        CHECK(!result.draws[0].slots.get(ef::DrawSlots::VertexViews,to).viewFormat);
        auto substitute=[&](u32 slot) {
            BatchDraw draw;
            draw.nonIndexed=true;draw.draw.count=3;draw.instances=1;
            if (!prepare_sets(cmd,s,g,result.draws[slot].slots,draw,nullptr) || draw.sets.size()!=1) return false;
            vkCmdBeginQuery(cmd,qp,query+slot,0);
            record_packet(cmd,s,g,draw);
            vkCmdEndQuery(cmd,qp,query+slot);
            return true;
        };
        const auto bytes=rt->metrics.streamBytes;
        CHECK(substitute(0) && substitute(1) && substitute(2) && rt->metrics.streamBytes==bytes);
        auto invalid=slice;
        invalid.length++;
        CHECK(!bind_texel(cmd,s,g,ef::DrawSlots::VertexViews,g.vs.t[to],invalid));
        invalid=slice;invalid.viewFormat=42;
        CHECK(!bind_texel(cmd,s,g,ef::DrawSlots::VertexViews,g.vs.t[to],invalid));
        auto &stamp=rt->desc.texelViews.at(views[1]).serial;
        ++stamp;
        CHECK(!bind_texel(cmd,s,g,ef::DrawSlots::VertexViews,g.vs.t[to],donor));
        --stamp;
        CHECK(substitute(3));
        vkCmdBeginQuery(cmd,qp,query+4,0);
        api.CmdDraw(cmd,3,1,0,0);
        vkCmdEndQuery(cmd,qp,query+4);
        return 0;
    }
    void release(VkDevice d) {
        using namespace ef::vk;
        onDestroyPipeline(d,pipeline,nullptr);
        onDestroyPipelineLayout(d,layout,nullptr);
        onDestroyDescriptorPool(d,pool,nullptr);
        onDestroyDescriptorSetLayout(d,shape,nullptr);
        for (auto v:views) onDestroyBufferView(d,v,nullptr);
        onDestroyBuffer(d,buffer,nullptr);
        vkFreeMemory(d,memory,nullptr);
    }
};
