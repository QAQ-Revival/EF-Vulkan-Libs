#include <windows.h>
#include <vulkan/vulkan.h>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <stdexcept>
#include "rules.h"
bool start_runtime(HMODULE loader, const std::filesystem::path &base);

#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed line " << __LINE__ << ": " #expr "\n"; return 1; } } while (0)
#define VK(expr) CHECK((expr) == VK_SUCCESS)
using ef::u32;

VkShaderModule shader(VkDevice device, const char *file) {
    std::ifstream f(file, std::ios::binary | std::ios::ate);
    if (!f) return nullptr;
    std::vector<u32> words(size_t(f.tellg())/4);
    f.seekg(0);
    f.read(reinterpret_cast<char*>(words.data()), words.size()*4);
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = words.size()*4;
    info.pCode = words.data();
    VkShaderModule m{};
    auto create = reinterpret_cast<PFN_vkCreateShaderModule>(vkGetDeviceProcAddr(device,"vkCreateShaderModule"));
    return create(device, &info, nullptr, &m) == VK_SUCCESS ? m : nullptr;
}

int main() {
    const uint16_t indices[]{0,0,0, 0,1,2, 0,2,1, 0,0,0, 1,1,1, 1,2,0, 2,0,1, 0};
    const float vertices[]{-1,-1, 1,-1, 0,1};
    std::filesystem::create_directories("gpu-case/Mods");
    std::ofstream("gpu-case/Mods/m.ib", std::ios::binary).write(reinterpret_cast<const char*>(indices+3),6);
    std::ofstream("gpu-case/Mods/m.vb", std::ios::binary).write(reinterpret_cast<const char*>(vertices),sizeof(vertices));
    std::ofstream("gpu-case/Mods/mod.ini") << std::hex << std::setfill('0')
        << "[TextureOverrideReplace]\nhash=" << std::setw(8) << ef::crc32c(indices,6)
        << "\nmatch_first_index=0\nhandling=skip\nib=ResourceIB\nvb0=ResourceVB\ndrawindexed=3,0,0\n"
        << "[ResourceIB]\nfilename=m.ib\nformat=R16_UINT\n"
        << "[ResourceVB]\nfilename=m.vb\nstride=8\n"
        << "[TextureOverrideSkip]\nhash=" << std::setw(8) << ef::crc32c(indices+3,6) << "\nhandling=skip\n"
        << "[TextureOverrideMissing]\nhash=" << std::setw(8) << ef::crc32c(indices+6,6)
        << "\nhandling=skip\nib=ResourceMissing\ndrawindexed=3,0,0\n"
        << "[TextureOverrideScript]\nhash="<<std::setw(8)<<ef::crc32c(indices+12,6)
        << "\nmatch_index_count=3\nmatch_first_index=12\nif DRAW_TYPE == 4\nrun=CommandListTriangle\nendif\n"
        << "[CommandListTriangle]\nhandling=skip\nrun=CustomShaderPosition\nib=ResourceIB\nvb0=ref ResourceOutput\ndrawindexed=3,0,0\n"
        << "[ResourceOutput]\ntype=RWStructuredBuffer\nstride=8\narray=3\n"
        << "[CustomShaderPosition]\ncs=triangle.hlsl\ncs-u0=ref ResourceOutput\ncs-t0=ref ResourceVB\nx0=1\ndispatch=3,1,1\n"
        << "[TextureOverrideConfig]\nhash="<<std::setw(8)<<ef::crc32c(indices+15,6)
        << "\nmatch_index_count=3\nif vs->cb_size(0)==1 && vs-cb0->Size==16\n"
        << "handling=skip\nvs-cb0=copy ResourceZero\ndrawindexed=3,15,0\nendif\n"
        << "[ResourceZero]\ntype=RWBuffer\nformat=R32G32B32A32_FLOAT\narray=1\n";
    std::ofstream("gpu-case/Mods/triangle.hlsl") << R"(
        Texture1D<float4> IniParams : register(t120);
        RWStructuredBuffer<float2> Out : register(u0);
        StructuredBuffer<float2> Base : register(t0);
        [numthreads(1,1,1)]
        void main(uint3 id:SV_DispatchThreadID) {Out[id.x]=Base[id.x]*IniParams[0].x;}
    )";
    CHECK(start_runtime(GetModuleHandleW(L"vulkan-1.dll"),"gpu-case"));
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion=VK_API_VERSION_1_2;
    ii.pApplicationInfo=&app;
    VkInstance instance;
    VK(vkCreateInstance(&ii,nullptr,&instance));
    u32 n = 0;
    VK(vkEnumeratePhysicalDevices(instance,&n,nullptr));
    std::vector<VkPhysicalDevice> devices(n);
    VK(vkEnumeratePhysicalDevices(instance,&n,devices.data()));
    VkPhysicalDevice physical{};
    for (auto candidate : devices) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(candidate,&p);
        if (p.vendorID == 0x10de && p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            std::cout << p.deviceName << "\n";
            physical = candidate;
            break;
        }
    }
    CHECK(physical);
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,families.data());
    u32 family=0;
    while (family<n && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    CHECK(family<n);
    float priority=1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex=family; qi.queueCount=1; qi.pQueuePriorities=&priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount=1; di.pQueueCreateInfos=&qi;
    VkDevice d;
    const auto create = reinterpret_cast<PFN_vkCreateDevice>(vkGetInstanceProcAddr(instance,"vkCreateDevice"));
    VK(create(physical,&di,nullptr,&d));
    const auto get = reinterpret_cast<PFN_vkGetDeviceProcAddr>(vkGetInstanceProcAddr(instance,"vkGetDeviceProcAddr"));
#define API(name) const auto name = reinterpret_cast<PFN_vk##name>(get(d,"vk" #name)); CHECK(name)
    API(CreateBuffer); API(BindBufferMemory); API(MapMemory); API(UnmapMemory); API(DestroyBuffer);
    API(CreateGraphicsPipelines); API(BeginCommandBuffer); API(CmdBindVertexBuffers); API(CmdBindIndexBuffer);
    API(CmdBindPipeline); API(CmdDrawIndexed); API(DestroyDevice); API(AllocateCommandBuffers); API(DestroyCommandPool);
    API(CreateDescriptorSetLayout); API(AllocateDescriptorSets); API(UpdateDescriptorSets); API(CmdBindDescriptorSets);
    API(CreatePipelineLayout); API(DestroyPipelineLayout); API(DestroyPipeline); API(DestroyShaderModule);
    API(DestroyDescriptorPool); API(DestroyDescriptorSetLayout);
    VkQueue queue;
    vkGetDeviceQueue(d,family,0,&queue);
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.queueFamilyIndex=family;
    VkCommandPool pool;
    VK(vkCreateCommandPool(d,&poolInfo,nullptr,&pool));
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandBufferCount=1; ca.commandPool=pool;
    VkCommandBuffer cmd;
    VK(AllocateCommandBuffers(d,&ca,&cmd));
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.usage=VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    bi.size=528;
    VkBuffer b;
    VK(CreateBuffer(d,&bi,nullptr,&b));
    VkMemoryRequirements requirements;
    vkGetBufferMemoryRequirements(d,b,&requirements);
    VkPhysicalDeviceMemoryProperties mem;
    vkGetPhysicalDeviceMemoryProperties(physical,&mem);
    VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ma.allocationSize=requirements.size;
    const auto flags=VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    for (; ma.memoryTypeIndex<mem.memoryTypeCount; ++ma.memoryTypeIndex)
        if ((requirements.memoryTypeBits&(1u<<ma.memoryTypeIndex)) && (mem.memoryTypes[ma.memoryTypeIndex].propertyFlags&flags)==flags) break;
    CHECK(ma.memoryTypeIndex<mem.memoryTypeCount);
    VkDeviceMemory memory;
    VK(vkAllocateMemory(d,&ma,nullptr,&memory));
    VK(BindBufferMemory(d,b,memory,0));
    void *dst;
    VK(MapMemory(d,memory,0,bi.size,0,&dst));
    memcpy(dst,indices,sizeof(indices));
    memcpy(static_cast<char*>(dst)+sizeof(indices),vertices,sizeof(vertices));
    *reinterpret_cast<float*>(static_cast<char*>(dst)+512)=1;
    VkDescriptorSetLayoutBinding ub{4,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,1,VK_SHADER_STAGE_VERTEX_BIT};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount=1; dl.pBindings=&ub;
    VkDescriptorSetLayout sl;
    VK(CreateDescriptorSetLayout(d,&dl,nullptr,&sl));
    VkDescriptorPoolSize poolSize{ub.descriptorType,1};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets=1; dp.poolSizeCount=1; dp.pPoolSizes=&poolSize;
    VkDescriptorPool descriptors;
    VK(vkCreateDescriptorPool(d,&dp,nullptr,&descriptors));
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=descriptors;alloc.descriptorSetCount=1;alloc.pSetLayouts=&sl;
    VkDescriptorSet set;
    VK(AllocateDescriptorSets(d,&alloc,&set));
    VkDescriptorBufferInfo cbInfo{b,0,16};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet=set;write.dstBinding=4;write.descriptorCount=1;write.descriptorType=ub.descriptorType;write.pBufferInfo=&cbInfo;
    UpdateDescriptorSets(d,1,&write,0,nullptr);

    VkSubpassDescription subpass{};
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ri.subpassCount=1; ri.pSubpasses=&subpass;
    VkRenderPass pass;
    VK(vkCreateRenderPass(d,&ri,nullptr,&pass));
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass=pass; fi.width=32; fi.height=32; fi.layers=1;
    VkFramebuffer fb;
    VK(vkCreateFramebuffer(d,&fi,nullptr,&fb));
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout layout;
    li.setLayoutCount=1;li.pSetLayouts=&sl;
    VK(CreatePipelineLayout(d,&li,nullptr,&layout));
    VkPipelineShaderStageCreateInfo stages[]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,shader(d,"triangle.vert.spv"),"main"},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,shader(d,"triangle.frag.spv"),"main"}
    };
    CHECK(stages[0].module && stages[1].module);
    VkVertexInputBindingDescription vb{0,8,VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attr{0,0,VK_FORMAT_R32G32_SFLOAT,0};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount=1; vi.pVertexBindingDescriptions=&vb;
    vi.vertexAttributeDescriptionCount=1; vi.pVertexAttributeDescriptions=&attr;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport viewport{0,0,32,32,0,1};
    VkRect2D scissor{{0,0},{32,32}};
    VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vs.viewportCount=1; vs.pViewports=&viewport; vs.scissorCount=1; vs.pScissors=&scissor;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount=2; pi.pStages=stages; pi.pVertexInputState=&vi; pi.pInputAssemblyState=&ia;
    pi.pViewportState=&vs; pi.pRasterizationState=&rs; pi.pMultisampleState=&ms;
    pi.pColorBlendState=&cb; pi.layout=layout; pi.renderPass=pass;
    VkPipeline pipeline;
    VK(CreateGraphicsPipelines(d,nullptr,1,&pi,nullptr,&pipeline));
    VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qpi.queryType=VK_QUERY_TYPE_OCCLUSION; qpi.queryCount=7;
    VkQueryPool qp;
    VK(vkCreateQueryPool(d,&qpi,nullptr,&qp));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(BeginCommandBuffer(cmd,&begin));
    vkCmdResetQueryPool(cmd,qp,0,7);
    VkRenderPassBeginInfo rbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rbi.renderPass=pass; rbi.framebuffer=fb; rbi.renderArea=scissor;
    vkCmdBeginRenderPass(cmd,&rbi,VK_SUBPASS_CONTENTS_INLINE);
    CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    u32 dynamic=512;
    CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,1,&dynamic);
    VkDeviceSize offset=sizeof(indices);
    CmdBindVertexBuffers(cmd,0,1,&b,&offset);
    CmdBindIndexBuffer(cmd,b,0,VK_INDEX_TYPE_UINT16);
    for (u32 i=0;i<7;++i) {
        vkCmdBeginQuery(cmd,qp,i,0);
        CmdDrawIndexed(cmd,3,1,i*3,0,0);
        vkCmdEndQuery(cmd,qp,i);
    }
    vkCmdEndRenderPass(cmd);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1; submit.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(queue));
    u32 samples[7]{};
    VK(vkGetQueryPoolResults(d,qp,0,7,sizeof(samples),samples,sizeof(u32),VK_QUERY_RESULT_WAIT_BIT));
    std::cout << "replace, skip, missing, unmatched, compute, constant, restore:";
    for(auto value:samples) std::cout << ' ' << value;
    std::cout << '\n';
    CHECK(samples[0] && !samples[1] && samples[2] && !samples[3] && samples[4] && !samples[5] && samples[6]);
    vkDestroyQueryPool(d,qp,nullptr);
    DestroyCommandPool(d,pool,nullptr);
    DestroyPipeline(d,pipeline,nullptr);
    DestroyPipelineLayout(d,layout,nullptr);
    DestroyDescriptorPool(d,descriptors,nullptr);
    DestroyDescriptorSetLayout(d,sl,nullptr);
    for(auto &s:stages) DestroyShaderModule(d,s.module,nullptr);
    vkDestroyFramebuffer(d,fb,nullptr);
    vkDestroyRenderPass(d,pass,nullptr);
    UnmapMemory(d,memory);
    DestroyBuffer(d,b,nullptr);
    vkFreeMemory(d,memory,nullptr);
    DestroyDevice(d,nullptr);
    vkDestroyInstance(instance,nullptr);
}
