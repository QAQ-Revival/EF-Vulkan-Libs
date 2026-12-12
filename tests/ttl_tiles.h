#pragma once
#include "ttl_capture_inputs.h"
#include "vulkan/ttl/layers.h"

namespace ttl_test {
using ef::ttl::Tile;
constexpr VkExtent2D screen{8,8};
constexpr VkRect2D areas[]={
    {{3,3},{4,4}},{{5,1},{3,3}},{{1,5},{3,3}},{{7,7},{1,1}}
};
inline VkViewport original(bool flip) {return {0,flip?8.f:0.f,8.f,flip?-8.f:8.f,0,1};}
inline void checkTilePolicy(const Code &code) {
    using ef::ttl::ScreenUse;
    using ef::ttl::checkLit;
    auto probe=[](const char *source) {
        std::string error;
        auto words=ef::compile_hlsl(source,VK_SHADER_STAGE_FRAGMENT_BIT,error);
        CHECK(!words.empty());
        return checkLit(words);
    };
    CHECK(checkLit(code.lit)==ScreenUse::Independent);
    CHECK(checkLit(code.vs)!=ScreenUse::Independent);
    CHECK(checkLit({})==ScreenUse::Invalid);
    CHECK(probe("float4 main(float4 p:SV_Position):SV_Target0{return p;}")==ScreenUse::FragCoord);
    CHECK(probe("float4 main(bool f:SV_IsFrontFace):SV_Target0{return f?1:0;}")==ScreenUse::OtherBuiltin);
    CHECK(probe("float4 main(float4 v:TEXCOORD0):SV_Target0{return ddx(v);}")==ScreenUse::Unsupported);
    VkPhysicalDeviceLimits limits{};
    limits.maxFramebufferWidth=limits.maxFramebufferHeight=limits.maxImageDimension2D=8192;
    limits.maxViewportDimensions[0]=limits.maxViewportDimensions[1]=8192;
    limits.viewportBoundsRange[0]=-8192;limits.viewportBoundsRange[1]=8192;
    auto t=Tile::plan(screen,areas[0],original(true),limits);
    CHECK(t && t->storage().offset.x==2 && t->storage().offset.y==2);
    CHECK(t->storage().extent.width==6 && t->storage().extent.height==6);
    CHECK(ef::ttl::LayerPool::tileBytes(*t,1)==64*24);
    CHECK(ef::ttl::LayerPool::tileBytes(*t,5)==(64+3*36)*24);
    ef::ttl::LayerPool rejected(nullptr,nullptr,{},(64+3*36)*24-1);
    CHECK(rejected.beginTiled(1,*t)->reserve(4)==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    CHECK(rejected.residentBytes()==0);
    CHECK(t->viewport().x==0 && t->viewport().y==8 && t->viewport().height==-8);
    CHECK(Tile::plan(screen,areas[0],t->viewport(),limits)==t);
    CHECK(!Tile::plan(screen,areas[0],{-2,6,8,-8,0,1},limits));
    CHECK(!Tile::plan(screen,{{-1,0},{2,2}},original(false),limits));
    CHECK(!Tile::plan(screen,{{7,7},{2,2}},original(false),limits));
    CHECK(!Tile::plan(screen,{{7,7},{UINT32_MAX,2}},original(false),limits));
    CHECK(!Tile::plan(screen,{},original(false),limits));
    CHECK(!Tile::plan(screen,areas[1],{0,0,8,7,0,1},limits));
    auto odd=Tile::plan({9,7},{{8,6},{1,1}},{0,7,9,-7,0,1},limits);
    CHECK(odd && odd->storage().extent.width==1 && odd->storage().extent.height==1);
    auto anchored=Tile::plan(screen,{{1,1},{2,2}},original(false),limits);
    CHECK(anchored && !anchored->offset() && ef::ttl::LayerPool::tileBytes(*anchored,3)==3*4*4*24);
    limits.viewportBoundsRange[1]=7;
    CHECK(!Tile::plan(screen,areas[0],original(false),limits));
    std::cout<<"tilePolicy=ok FragCoord=refused unknown=refused\n";
}

inline void tileFootprint(VkDevice device) {
    auto query=[&](VkExtent2D area,VkImageUsageFlags transfer) {
        VkDeviceSize bytes=0;
        for (auto format:{VK_FORMAT_R16G16B16A16_SFLOAT,VK_FORMAT_D32_SFLOAT}) {
            VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            image.imageType=VK_IMAGE_TYPE_2D;image.format=format;image.extent={area.width,area.height,1};
            image.mipLevels=1;image.arrayLayers=2;image.samples=VK_SAMPLE_COUNT_1_BIT;
            image.usage=VK_IMAGE_USAGE_SAMPLED_BIT|transfer|(format==VK_FORMAT_D32_SFLOAT?
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
            VkImage handle{};
            VK(vkCreateImage(device,&image,nullptr,&handle));
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(device,handle,&req);
            vkDestroyImage(device,handle,nullptr);
            bytes+=req.size;
        }
        return bytes;
    };
    const auto archive=query({1920,1080},VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    const auto middle=query({2880,1620},VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    const auto corner=query({3840,2160},VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    std::cout<<"archive="<<archive<<" middle="<<middle<<" corner="<<corner
             <<" middle4="<<middle+archive*3<<" corner4="<<corner+archive*3<<'\n';
}
}
