#pragma once
#include <array>
#include <string_view>

namespace ef::script {
// Names and defaults shared by the compiler, staged reads and application.
inline constexpr std::string_view colorFields[]={"hue","saturation","value","intensity","mix"};
inline constexpr std::array<float,5> colorDefaults{0,0,0,1,1};
inline constexpr std::string_view baseFields[]={"diffuse","lightmap","normal"};
inline constexpr std::string_view materialPrefix="material.";

inline int parameter_index(std::string_view field) {
    for (unsigned i=0;i<std::size(colorFields);++i) if (field==colorFields[i]) return int(i);
    return -1;
}
inline int base_index(std::string_view field) {
    for (unsigned i=0;i<std::size(baseFields);++i) if (field==baseFields[i]) return int(i);
    return -1;
}
inline bool texture_field(std::string_view field) {
    return base_index(field)>=0 || field=="glow" || field=="cutout" || field=="rain";
}
}
