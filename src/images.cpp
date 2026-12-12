#include "images.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <fstream>
#include <algorithm>
#include <bit>

namespace ef {
using Microsoft::WRL::ComPtr;
struct PixelType { u32 dxgi; VkFormat format; u32 bytes; bool block; };
static constexpr PixelType pixelTypes[]{
    {2,VK_FORMAT_R32G32B32A32_SFLOAT,16}, {10,VK_FORMAT_R16G16B16A16_SFLOAT,8},
    {28,VK_FORMAT_R8G8B8A8_UNORM,4}, {29,VK_FORMAT_R8G8B8A8_SRGB,4},
    {42,VK_FORMAT_R32_UINT,4}, {57,VK_FORMAT_R16_UINT,2}, {62,VK_FORMAT_R8_UINT,1},
    {24,VK_FORMAT_A2B10G10R10_UNORM_PACK32,4}, {26,VK_FORMAT_B10G11R11_UFLOAT_PACK32,4},
    {41,VK_FORMAT_R32_SFLOAT,4}, {56,VK_FORMAT_R16_UNORM,2},
    {49,VK_FORMAT_R8G8_UNORM,2}, {61,VK_FORMAT_R8_UNORM,1}, {87,VK_FORMAT_B8G8R8A8_UNORM,4},
    {91,VK_FORMAT_B8G8R8A8_SRGB,4},
    {71,VK_FORMAT_BC1_RGBA_UNORM_BLOCK,8,true}, {72,VK_FORMAT_BC1_RGBA_SRGB_BLOCK,8,true},
    {74,VK_FORMAT_BC2_UNORM_BLOCK,16,true}, {75,VK_FORMAT_BC2_SRGB_BLOCK,16,true},
    {77,VK_FORMAT_BC3_UNORM_BLOCK,16,true}, {78,VK_FORMAT_BC3_SRGB_BLOCK,16,true},
    {80,VK_FORMAT_BC4_UNORM_BLOCK,8,true}, {81,VK_FORMAT_BC4_SNORM_BLOCK,8,true},
    {83,VK_FORMAT_BC5_UNORM_BLOCK,16,true}, {84,VK_FORMAT_BC5_SNORM_BLOCK,16,true},
    {95,VK_FORMAT_BC6H_UFLOAT_BLOCK,16,true}, {96,VK_FORMAT_BC6H_SFLOAT_BLOCK,16,true},
    {98,VK_FORMAT_BC7_UNORM_BLOCK,16,true}, {99,VK_FORMAT_BC7_SRGB_BLOCK,16,true}
};
VkFormat image_format(u32 dxgi) {
    for(auto &t:pixelTypes) if (t.dxgi==dxgi) return t.format;
    return VK_FORMAT_UNDEFINED;
}
u32 dxgi_format(VkFormat format) {
    if (format==VK_FORMAT_D32_SFLOAT) return 40;
    if (format==VK_FORMAT_D24_UNORM_S8_UINT) return 45;
    if (format==VK_FORMAT_D16_UNORM) return 55;
    if (format==VK_FORMAT_BC1_RGB_UNORM_BLOCK) return 71;
    if (format==VK_FORMAT_BC1_RGB_SRGB_BLOCK) return 72;
    for(auto &t:pixelTypes) if (t.format==format) return t.dxgi;
    return 0;
}
size_t image_bytes(VkFormat format,u32 w,u32 h) {
    const auto dxgi=dxgi_format(format);
    for(auto &t:pixelTypes) if (t.dxgi==dxgi)
        return t.block?((size_t(w)+3)/4)*((size_t(h)+3)/4)*t.bytes:size_t(w)*h*t.bytes;
    return 0;
}
Texture::~Texture() {
    if (base) destroyView(device,base,nullptr);
    if (alternate) destroyView(device,alternate,nullptr);
    if (view) destroyView(device,view,nullptr);
    if (image) destroy(device,image,nullptr);
    if (memory) freeMemory(device,memory,nullptr);
}

VkFormat paired_format(VkFormat format) {
    switch (dxgi_format(format)) {
    case 28:return image_format(29); case 29:return image_format(28);
    case 71:return image_format(72); case 72:return image_format(71);
    case 74:return image_format(75); case 75:return image_format(74);
    case 77:return image_format(78); case 78:return image_format(77);
    case 87:return image_format(91); case 91:return image_format(87);
    case 98:return image_format(99); case 99:return image_format(98);
    default:return VK_FORMAT_UNDEFINED;
    }
}
VkImageView Texture::sampled(uint16_t requested) {
    if (!requested || requested==27 || requested==dxgi_format(format)) return view;
    const auto other=paired_format(format);
    if (other==VK_FORMAT_UNDEFINED || dxgi_format(other)!=requested) return view;
    if (alternate) return alternate;
    // A storage image can be sampled through an sRGB view. Restrict the
    // alternate view to sampling because sRGB does not support UAV writes.
    VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    usage.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.pNext=&usage;
    info.image=image;info.viewType=VK_IMAGE_VIEW_TYPE_2D;info.format=other;
    info.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,mips,0,1};
    VkImageView result{};
    if (createView(device,&info,nullptr,&result)!=VK_SUCCESS) return {};
    alternate=result;
    return result;
}
VkImageView Texture::storage() {
    if (mips==1) return view;
    if (base) return base;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image=image;info.viewType=VK_IMAGE_VIEW_TYPE_2D;info.format=format;
    info.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkImageView result{};
    if (createView(device,&info,nullptr,&result)!=VK_SUCCESS) return {};
    base=result;
    return result;
}

static bool plan_levels(ImagePixels &out,u32 count) {
    if (!count || count>u32(std::bit_width(std::max(out.width,out.height)))) return false;
    size_t bytes=0;
    out.levels.resize(count);
    for (u32 i=0;i<count;++i) {
        auto &level=out.levels[i];
        level.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,i,0,1};
        level.imageExtent={std::max(1u,out.width>>i),std::max(1u,out.height>>i),1};
        auto n=image_bytes(out.format,level.imageExtent.width,level.imageExtent.height);
        if (!n) return false;
        level.bufferOffset=(bytes+3)&~size_t(3);
        bytes=size_t(level.bufferOffset)+n;
    }
    if (bytes>512ull*1024*1024) return false;
    out.bytes.resize(bytes);
    return true;
}

static bool read_dds(std::ifstream &f,ImagePixels &out) {
    u32 h[32]{};
    if (!f.read(reinterpret_cast<char *>(h),sizeof(h)) || h[1]!=124 || h[19]!=32 ||
        !h[3] || !h[4] || h[3]>16384 || h[4]>16384 || (h[28]&0x200)) return false;
    out.width=h[4];out.height=h[3];
    switch(h[21]) {
    case 0x30315844: {
        u32 extra[5]{};
        if (!f.read(reinterpret_cast<char *>(extra),sizeof(extra)) || extra[1]!=3 || extra[3]!=1) return false;
        out.format=image_format(extra[0]); break;
    }
    case 0x31545844: out.format=image_format(71);break;
    case 0x33545844: out.format=image_format(74);break;
    case 0x35545844: out.format=image_format(77);break;
    case 0x31495441: case 0x55344342: out.format=image_format(80);break;
    case 0x32495441: case 0x55354342: out.format=image_format(83);break;
    case 0: if (h[22]!=32) return false; out.format=image_format(h[23]==255?28:87);break;
    default: return false;
    }
    if (!plan_levels(out,std::max(1u,h[7]))) return false;
    for (const auto &level:out.levels) {
        const auto size=image_bytes(out.format,level.imageExtent.width,level.imageExtent.height);
        if (!f.read(reinterpret_cast<char *>(out.bytes.data()+level.bufferOffset),size)) return false;
    }
    return true;
}

static bool srgb_png(IWICBitmapFrameDecode *frame) {
    ComPtr<IWICMetadataQueryReader> metadata;
    if (FAILED(frame->GetMetadataQueryReader(&metadata))) return false;
    PROPVARIANT tag{};
    const bool srgb=SUCCEEDED(metadata->GetMetadataByName(L"/sRGB/RenderingIntent",&tag)) && tag.vt==VT_UI1;
    PropVariantClear(&tag);
    if (srgb) return true;
    const bool gamma=SUCCEEDED(metadata->GetMetadataByName(L"/gAMA/ImageGamma",&tag)) &&
        tag.vt==VT_UI4 && tag.ulVal==45455;
    PropVariantClear(&tag);
    return gamma;
}

bool read_pixels(const std::filesystem::path &file,ImagePixels &out) {
    std::ifstream f(file,std::ios::binary);
    u32 magic{};
    if (!f.read(reinterpret_cast<char *>(&magic),4)) return false;
    if (magic==0x20534444) {f.seekg(0);return read_dds(f,out);}
    struct Apartment {
        HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment(){if (SUCCEEDED(hr)) CoUninitialize();}
    } apartment;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&out.width,&out.height)) ||
        !out.width || !out.height || out.width>16384 || out.height>16384 ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,
            nullptr,0,WICBitmapPaletteTypeCustom))) return false;
    // Preserve the file's encoded bytes. Sampling an sRGB view performs
    // the conversion exactly once, including when a compute shader merges layers.
    out.format=magic==0x474e5089 && srgb_png(frame.Get())?VK_FORMAT_R8G8B8A8_SRGB:VK_FORMAT_R8G8B8A8_UNORM;
    if (!plan_levels(out,1)) return false;
    return SUCCEEDED(converter->CopyPixels(nullptr,out.width*4,static_cast<UINT>(out.bytes.size()),out.bytes.data()));
}
}
