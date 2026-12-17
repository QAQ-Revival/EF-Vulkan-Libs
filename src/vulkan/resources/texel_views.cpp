#include "texel_views.h"
#include "vulkan/hooks.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
enum class Scalar { Float,Uint,Sint };
struct Format {
    std::string_view name;
    uint16_t dxgi;
    VkFormat vk;
    u32 stride;
    Scalar scalar=Scalar::Float;
};
constexpr Format formats[]{
    {"r32g32b32a32_float",2,VK_FORMAT_R32G32B32A32_SFLOAT,16},
    {"r32g32b32a32_uint",3,VK_FORMAT_R32G32B32A32_UINT,16,Scalar::Uint},
    {"r32g32b32a32_sint",4,VK_FORMAT_R32G32B32A32_SINT,16,Scalar::Sint},
    {"r32g32b32_float",6,VK_FORMAT_R32G32B32_SFLOAT,12},
    {"r16g16b16a16_float",10,VK_FORMAT_R16G16B16A16_SFLOAT,8},
    {"r16g16b16a16_unorm",11,VK_FORMAT_R16G16B16A16_UNORM,8},
    {"r16g16b16a16_uint",12,VK_FORMAT_R16G16B16A16_UINT,8,Scalar::Uint},
    {"r32g32_float",16,VK_FORMAT_R32G32_SFLOAT,8},
    {"r32g32_uint",17,VK_FORMAT_R32G32_UINT,8,Scalar::Uint},
    {"r32g32_sint",18,VK_FORMAT_R32G32_SINT,8,Scalar::Sint},
    {"r10g10b10a2_unorm",24,VK_FORMAT_A2B10G10R10_UNORM_PACK32,4},
    {"r11g11b10_float",26,VK_FORMAT_B10G11R11_UFLOAT_PACK32,4},
    {"r8g8b8a8_unorm",28,VK_FORMAT_R8G8B8A8_UNORM,4},
    {"r32_float",41,VK_FORMAT_R32_SFLOAT,4},
    {"r32_uint",42,VK_FORMAT_R32_UINT,4,Scalar::Uint},
    {"r32_sint",43,VK_FORMAT_R32_SINT,4,Scalar::Sint},
    {"r8g8_unorm",49,VK_FORMAT_R8G8_UNORM,2},
    {"r16_float",54,VK_FORMAT_R16_SFLOAT,2},
    {"r16_unorm",56,VK_FORMAT_R16_UNORM,2},
    {"r16_uint",57,VK_FORMAT_R16_UINT,2,Scalar::Uint},
    {"r16_sint",59,VK_FORMAT_R16_SINT,2,Scalar::Sint},
    {"r8_unorm",61,VK_FORMAT_R8_UNORM,1},
    {"r8_uint",62,VK_FORMAT_R8_UINT,1,Scalar::Uint},
    {"r8_sint",64,VK_FORMAT_R8_SINT,1,Scalar::Sint}
};
const Format *find_format(VkFormat vk) {
    for (const auto &f:formats) if (f.vk==vk) return &f;
    return nullptr;
}
const Format *find_format(const View &v) {
    for (const auto &f:formats) if (v.viewFormat?v.viewFormat==f.dxgi:v.data->format==f.name) return &f;
    return nullptr;
}
bool compatible(const Register &slot,const Format &format) {
    if (slot.type!=VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER || slot.descriptors!=1 || !slot.readOnly) return false;
    return (slot.uintImage?Scalar::Uint:slot.sintImage?Scalar::Sint:Scalar::Float)==format.scalar;
}
}

VkResult VKAPI_CALL onCreateBufferView(VkDevice d,const VkBufferViewCreateInfo *info,
                                       const VkAllocationCallbacks *a,VkBufferView *out) {
    const auto result=api.CreateBufferView(d,info,a,out);
    if (result!=VK_SUCCESS || d!=active.load() || info->pNext || info->flags) return result;
    auto format=find_format(info->format);
    if (!format) return result;
    std::unique_lock lock(rt->guard);
    auto found=rt->buffers.find(info->buffer);
    if (found==rt->buffers.end() || info->offset>=found->second.size) return result;
    const auto left=found->second.size-info->offset;
    const auto bytes=info->range==VK_WHOLE_SIZE?left-left%format->stride:info->range;
    if (!bytes || bytes>left || bytes%format->stride) return result;
    rt->desc.texelViews[*out]={{info->buffer,info->offset,bytes},info->format,found->second.serial,++rt->nextResource};
    return result;
}

void VKAPI_CALL onDestroyBufferView(VkDevice d,VkBufferView view,const VkAllocationCallbacks *a) {
    if (d==active.load()) {
        std::unique_lock lock(rt->guard);
        rt->desc.texelViews.erase(view);
    }
    api.DestroyBufferView(d,view,a);
}

const DescriptorState::TexelView *live_texel(const Descriptor &entry) {
    const auto view=rt->desc.texelViews.find(entry.texel);
    if (view==rt->desc.texelViews.end() || !entry.bufferStamp || entry.bufferStamp!=view->second.serial) return nullptr;
    auto buffer=rt->buffers.find(view->second.window.buffer);
    return buffer!=rt->buffers.end() && buffer->second.serial==view->second.bufferSerial?&view->second:nullptr;
}

View texel_source(const CommandState &state,const Register &slot,const Descriptor &entry,int source) {
    auto view=live_texel(entry);
    if (!view) return {};
    const auto *format=find_format(view->format);
    if (!format || !compatible(slot,*format)) return {};
    const auto &b=view->window;
    auto v=game_view({b.buffer,b.offset},b.range,format->stride,source,&state);
    if (!v.data) return {};
    v.data->texelViewSerial=view->serial;
    v.data->format=format->name;
    return v;
}

namespace {
VkBufferView private_view(VkCommandBuffer cmd,VkDescriptorBufferInfo b,const Format &format,uint64_t serial) {
    if (!b.buffer || !rt->texelAlignment || b.offset%rt->texelAlignment ||
        !api.CreateBufferView || !api.DestroyBufferView || !api.GetPhysicalDeviceFormatProperties) return {};
    const auto key=std::tuple{b.buffer,b.offset,b.range,format.vk,serial};
    auto &views=rt->recordings[cmd].texelViews;
    if (auto i=views.find(key);i!=views.end()) return i->second;
    VkFormatProperties props{};
    api.GetPhysicalDeviceFormatProperties(rt->physical,format.vk,&props);
    if (!(props.bufferFeatures&VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT)) return {};
    VkBufferViewCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO};
    info.buffer=b.buffer;info.offset=b.offset;info.range=b.range;info.format=format.vk;
    auto [it,created]=views.try_emplace(key);
    if (api.CreateBufferView(rt->device,&info,nullptr,&it->second)!=VK_SUCCESS) {
        views.erase(it);
        return {};
    }
    return it->second;
}
}

VkBufferView bind_texel(VkCommandBuffer cmd,const CommandState &state,const GraphicsPipeline &layout,
                        DrawSlots::Stage stage,const Register &target,const View &v) {
    if (!v.data || v.data->image || v.data->structured ||
        (stage!=DrawSlots::VertexViews && stage!=DrawSlots::PixelViews)) return {};
    const auto *format=find_format(v);
    if (!format || !compatible(target,*format)) return {};
    const auto bytes=v.size();
    if (!bytes || bytes%format->stride || bytes/format->stride>rt->maxTexels) return {};
    const bool vs=stage==DrawSlots::VertexViews;
    const auto &other=vs?layout.ps:layout.vs;
    const auto uses=[&](const Register &slot) {
        return std::any_of(other.bindings.begin(),other.bindings.end(),[&](const Register &r){
            return r.binding==slot.binding && r.set==slot.set;
        });
    };
    if (!v.data->texelViewSerial) {
        if (v.data->bufferSerial || v.data->mapped || v.original>=0 || uses(target)) return {};
        const auto b=snapshot(cmd,v,0,true);
        return private_view(cmd,{b.buffer,b.offset,bytes},*format,0);
    }

    // Re-resolve the donor at draw time. The application already keeps
    // this buffer live through submission, including GPU-only allocations.
    const auto &slots=vs?layout.vs.t:layout.ps.t;
    const int i=v.original-DrawSlots::source_slot(stage,0);
    if (i<0 || i>=128 || size_t(i)>=slots.size()) return {};
    const auto &slot=slots[i];
    if (slot.descriptors!=1 || !slot.readOnly || slot.type!=target.type ||
        (uses(target) && !uses(slot))) return {};
    u32 dynamic{};
    auto donor=descriptor(state,slot,dynamic);
    auto source=donor?live_texel(*donor):nullptr;
    if (!source || v.data->texelViewSerial!=source->serial || v.data->bufferSerial!=source->bufferSerial) return {};
    const auto &b=source->window;
    if (v.data->bindingOffset!=b.offset || v.data->bindingLength!=b.range ||
        v.offset>=b.range || bytes>b.range-v.offset || v.offset%format->stride) return {};
    const auto result=!v.offset && bytes==b.range && format->vk==source->format
        ?donor->texel:private_view(cmd,{b.buffer,b.offset+v.offset,bytes},*format,source->bufferSerial);
    if (result) {
        ++rt->metrics.directBufferRefs;
        rt->metrics.directBufferBytes+=bytes;
    }
    return result;
}
} // namespace ef::vk
