#pragma once
#include "ttl_capture_pixels.h"
#include "shader/patch.h"

namespace ttl_test {
struct Code {
    std::vector<U> vs,lit;
    ef::ttl::MaskCode opacity;
    ef::ttl::Shaders composite;
    void compile() {
        constexpr auto mesh=R"hlsl(
struct Vertex { float4 pos:SV_Position; float4 uv:TEXCOORD0; };
#ifdef VERTEX_SHADER
Vertex main(float3 position:POSITION, float4 data:TEXCOORD0) {
    Vertex v;
    v.pos=float4(position,1.0);
    v.uv=data;
    return v;
}
#endif
#ifdef PIXEL_SHADER
struct Lit { float4 color:SV_Target0; float4 auxiliary:SV_Target1; };
Lit main(float4 uv:TEXCOORD0) {
    Lit result;
    result.color=float4(uv.zw,0.0,1.0);
    result.auxiliary=float4(uv.xy,1,1);
    return result;
}
#endif
)hlsl";
        std::string error;
        vs=ef::compile_hlsl(mesh,VK_SHADER_STAGE_VERTEX_BIT,error);
        auto fs=ef::compile_hlsl(mesh,VK_SHADER_STAGE_FRAGMENT_BIT,error);
        CHECK(!vs.empty() && !fs.empty());
        // Exercise the actual runtime cutout transform rather than a test-only discard.
        auto patched=ef::material_fragment(fs,1,ef::FragmentMode::Cutout,error);
        CHECK(patched.mask && patched.matched && !patched.words.empty());
        lit=std::move(patched.words);
        CHECK(!opacity.compile(1,3,error));
        CHECK(opacity.compile(3,2,error));
        CHECK(opacity.compile(1,4,error));
        CHECK(composite.compile(error));
        std::cout<<"nativeCutout=1 uv2=1 uv4=1\n";
    }
};

struct Inputs {
    VkDevice d{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    Image map;
    void create(const Device &dev) {
        d=dev.d;
        VkBufferCreateInfo buf{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buf.size=sizeof(Data);
        buf.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|
                  VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        VK(vkCreateBuffer(d,&buf,nullptr,&buffer));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,buffer,&req);
        memory=dev.allocate(req,VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
        VK(vkBindBufferMemory(d,buffer,memory,0));
        void *p{};
        VK(vkMapMemory(d,memory,0,sizeof(Data),0,&p));
        const Data data;
        std::memcpy(p,&data,sizeof(data));
        vkUnmapMemory(d,memory);

        map.d=d;
        map.range={VK_IMAGE_ASPECT_COLOR_BIT,0,3,0,1};
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType=VK_IMAGE_TYPE_2D;info.format=VK_FORMAT_R32G32B32A32_SFLOAT;
        info.extent={8,4,1};info.mipLevels=3;info.arrayLayers=1;info.samples=VK_SAMPLE_COUNT_1_BIT;
        info.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VK(vkCreateImage(d,&info,nullptr,&map.image));
        vkGetImageMemoryRequirements(d,map.image,&req);
        map.memory=dev.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkBindImageMemory(d,map.image,map.memory,0));
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image=map.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=info.format;
        view.subresourceRange=map.range;
        map.views.resize(1);
        VK(vkCreateImageView(d,&view,nullptr,&map.views[0]));
    }
    void uniformOnly() const {
        std::array<AlignedParams,4> slices{};
        for (U i=0;i<4;++i)
            slices[i].value={Data::uniform[i],0,0,i<3?ef::ttl::MaskParams::cutout:0u};
        void *p{};
        VK(vkMapMemory(d,memory,0,sizeof(slices),0,&p));
        std::memcpy(p,slices.data(),sizeof(slices));
        vkUnmapMemory(d,memory);
    }
    void upload(VkCommandBuffer cmd) const {
        constexpr auto copy=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        map.barrier(cmd,VK_IMAGE_LAYOUT_UNDEFINED,copy,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy regions[3]{};
        VkDeviceSize offset=offsetof(Data,mask);
        for (U m=0;m<3;++m) {
            auto &r=regions[m];
            r.bufferOffset=offset;
            r.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,m,0,1};
            r.imageExtent={8u>>m,4u>>m,1};
            offset+=r.imageExtent.width*r.imageExtent.height*sizeof(Color);
        }
        vkCmdCopyBufferToImage(cmd,buffer,map.image,copy,3,regions);
        map.barrier(cmd,copy,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT);
    }
    ef::ttl::CaptureDraw bind(VkCommandBuffer cmd,const Images &images,U i) const {
        const VkDeviceSize vertexOffset=offsetof(Data,mesh)+i*13*sizeof(Vertex);
        vkCmdBindVertexBuffers(cmd,0,1,&buffer,&vertexOffset);
        vkCmdBindIndexBuffer(cmd,buffer,offsetof(Data,indices),VK_INDEX_TYPE_UINT32);
        ef::ttl::CaptureDraw draw;
        draw.count=i==3?3:12;draw.first=3;draw.base=1;
        draw.params={buffer,i*sizeof(AlignedParams),sizeof(ef::ttl::MaskParams)};
        draw.mask.view=map.views[0];
        draw.cutout.view=images.colors.views[i==3?1:0];
        return draw;
    }
    ~Inputs() {
        if (buffer) vkDestroyBuffer(d,buffer,nullptr);
        if (memory) vkFreeMemory(d,memory,nullptr);
    }
};
}
