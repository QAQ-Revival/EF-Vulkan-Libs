#pragma once
#include "shader/shader.h"
#include "efmi/resources.h"
#include <map>

namespace ef {
inline VkFormat compute_texel_format(const Data &d,const Register &r) {
    static const std::map<std::string,VkFormat> map={
        {"r32_uint",VK_FORMAT_R32_UINT},{"r32_sint",VK_FORMAT_R32_SINT},{"r32_float",VK_FORMAT_R32_SFLOAT},
        {"r16_uint",VK_FORMAT_R16_UINT},{"r16_sint",VK_FORMAT_R16_SINT},{"r16_float",VK_FORMAT_R16_SFLOAT},
        {"r8_uint",VK_FORMAT_R8_UINT},{"r8_sint",VK_FORMAT_R8_SINT},
        {"r32g32_sint",VK_FORMAT_R32G32_SINT},{"r32g32b32a32_sint",VK_FORMAT_R32G32B32A32_SINT},
        {"r32g32_float",VK_FORMAT_R32G32_SFLOAT},{"r32g32_uint",VK_FORMAT_R32G32_UINT},
        {"r32g32b32_float",VK_FORMAT_R32G32B32_SFLOAT},{"r32g32b32a32_float",VK_FORMAT_R32G32B32A32_SFLOAT},
        {"r32g32b32a32_uint",VK_FORMAT_R32G32B32A32_UINT},{"r16g16b16a16_uint",VK_FORMAT_R16G16B16A16_UINT},
        {"r16g16b16a16_unorm",VK_FORMAT_R16G16B16A16_UNORM},{"r8g8b8a8_unorm",VK_FORMAT_R8G8B8A8_UNORM},
        {"r16g16b16a16_float",VK_FORMAT_R16G16B16A16_SFLOAT}
    };
    auto it=map.find(d.format);
    if (it==map.end()) return VK_FORMAT_UNDEFINED;
    // The script describes storage. HLSL selects the scalar interpretation
    // of a full-width texel. Never reinterpret a signed load as float.
    switch (it->second) {
    case VK_FORMAT_R32_UINT:case VK_FORMAT_R32_SINT:case VK_FORMAT_R32_SFLOAT:
        return r.sintImage?VK_FORMAT_R32_SINT:r.uintImage?VK_FORMAT_R32_UINT:VK_FORMAT_R32_SFLOAT;
    case VK_FORMAT_R32G32_UINT:case VK_FORMAT_R32G32_SINT:case VK_FORMAT_R32G32_SFLOAT:
        return r.sintImage?VK_FORMAT_R32G32_SINT:r.uintImage?VK_FORMAT_R32G32_UINT:VK_FORMAT_R32G32_SFLOAT;
    case VK_FORMAT_R32G32B32A32_UINT:case VK_FORMAT_R32G32B32A32_SINT:case VK_FORMAT_R32G32B32A32_SFLOAT:
        return r.sintImage?VK_FORMAT_R32G32B32A32_SINT:r.uintImage?VK_FORMAT_R32G32B32A32_UINT:VK_FORMAT_R32G32B32A32_SFLOAT;
    case VK_FORMAT_R8_UINT:case VK_FORMAT_R8_SINT:
        return r.sintImage?VK_FORMAT_R8_SINT:r.uintImage?VK_FORMAT_R8_UINT:VK_FORMAT_UNDEFINED;
    case VK_FORMAT_R16_UINT:case VK_FORMAT_R16_SINT:
        return r.sintImage?VK_FORMAT_R16_SINT:r.uintImage?VK_FORMAT_R16_UINT:VK_FORMAT_UNDEFINED;
    case VK_FORMAT_R16G16B16A16_UINT:
        return r.sintImage?VK_FORMAT_R16G16B16A16_SINT:r.uintImage?it->second:VK_FORMAT_UNDEFINED;
    default:return (r.uintImage || r.sintImage)?VK_FORMAT_UNDEFINED:it->second;
    }
}
} // namespace ef
