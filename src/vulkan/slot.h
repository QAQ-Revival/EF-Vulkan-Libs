#pragma once
#include <string_view>

namespace ef::vk {
inline int slot_of(std::string_view name,std::string_view prefix) {
    if (!name.starts_with(prefix)) return -1;
    int n=0;
    for(char c:name.substr(prefix.size())) {
        if (c<'0' || c>'9' || n>127) return -1;
        n=n*10+c-'0';
    }
    return n;
}
} // namespace ef::vk
