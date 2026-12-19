#include "virtual_key.h"
#include "vulkan/slot.h"
#include <map>
#include <windows.h>

namespace ef {
int virtual_key(std::string_view s) {
    using vk::slot_of;
    if (s.starts_with("vk_")) s.remove_prefix(3);
    if (s=="/") return VK_OEM_2;
    if (s.size()==1) {
        if (s[0]>='a' && s[0]<='z') return int(s[0]-'a'+'A');
        if (s[0]>='0' && s[0]<='9') return s[0];
        return VkKeyScanA(s[0])&255;
    }
    const int f=slot_of(s,"f");
    if (f>=1 && f<=24) return VK_F1+f-1;
    const int num=slot_of(s,"numpad");
    if (num>=0 && num<=9) return VK_NUMPAD0+num;
    static const std::map<std::string_view,int> special={
        {"shift",VK_SHIFT},{"control",VK_CONTROL},{"ctrl",VK_CONTROL},{"alt",VK_MENU},{"menu",VK_MENU},
        {"left",VK_LEFT},{"right",VK_RIGHT},{"up",VK_UP},{"down",VK_DOWN},{"return",VK_RETURN},
        {"back",VK_BACK},{"tab",VK_TAB},{"escape",VK_ESCAPE},{"space",VK_SPACE},{"home",VK_HOME},
        {"end",VK_END},{"insert",VK_INSERT},{"delete",VK_DELETE},{"prior",VK_PRIOR},{"next",VK_NEXT},
        {"lbutton",VK_LBUTTON},{"mbutton",VK_MBUTTON},{"rbutton",VK_RBUTTON},{"xbutton1",VK_XBUTTON1},
        {"xbutton2",VK_XBUTTON2},{"add",VK_ADD},{"subtract",VK_SUBTRACT},{"multiply",VK_MULTIPLY},
        {"decimal",VK_DECIMAL},{"divide",VK_DIVIDE},{"oem_2",VK_OEM_2},{"oem_5",VK_OEM_5}
    };
    auto it=special.find(s);
    return it==special.end()?0:it->second;
}
}
