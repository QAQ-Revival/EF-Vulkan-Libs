// Sample only the game's own bound controls, once per game frame.
static int virtual_key(std::string_view s) {
    if (s.starts_with("vk_")) s.remove_prefix(3);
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
static void present_scripts() {
    auto hwnd=GetForegroundWindow();
    DWORD owner=0;
    if (hwnd) GetWindowThreadProcessId(hwnd,&owner);
    const bool focused=owner==GetCurrentProcessId();
    const auto now=std::chrono::steady_clock::now();
    ef::Frame f;
    f.time=std::chrono::duration<float>(now-rt->started).count();
    if (focused) {
        RECT rect{}; POINT p{};
        if (GetClientRect(hwnd,&rect) && rect.right>0 && rect.bottom>0) {
            rt->windowW=rect.right;rt->windowH=rect.bottom;
            if (GetCursorPos(&p) && ScreenToClient(hwnd,&p)) {
                f.cursorX=float(p.x)/rect.right;f.cursorY=float(p.y)/rect.bottom;
            }
        }
        f.dpi=float(GetDpiForWindow(hwnd));
    }
    f.width=rt->windowW; f.height=rt->windowH;
    std::array<signed char,256> sampled{};
    auto pressed=[&](int k) {
        if (!focused || k<=0 || k>255) return false;
        if (!sampled[k]) sampled[k]=(GetAsyncKeyState(k)&0x8000)?1:-1;
        return sampled[k]>0;
    };
    f.pressed=[&](std::string_view chord) {
        while(!chord.empty()) {
            auto end=chord.find_first_of(" \t");
            auto name=chord.substr(0,end);
            if (name=="no_modifiers") {
                if (pressed(VK_SHIFT) || pressed(VK_CONTROL) || pressed(VK_MENU)) return false;
            } else if (!name.empty()) {
                bool inverse=name.starts_with("no_");
                if (inverse) name.remove_prefix(3);
                auto key=virtual_key(name);
                if (!key || pressed(key)==inverse) return false;
            }
            if (end==chord.npos) break;
            chord.remove_prefix(end+1);
        }
        return true;
    };
    const bool reload=pressed(VK_F10);
    if (reload && !rt->reloadKey) {
        rt->scripts.persist(rt->base/"ef-vulkan-user.ini");
        rt->kernels.reload();
        rt->reloadUI.store(true);
        rt->scripts.load(rt->base/"Mods");
        // Every buffer already recorded remains pinned to its own command buffer.
        rt->uploads.clear();
        rt->log<<"F10 reloaded "<<rt->scripts.stats().files<<" scripts"<<std::endl;
    }
    rt->reloadKey=reload;
    rt->scripts.present(f);
    if (now-rt->saved>std::chrono::seconds(2)) {
        rt->scripts.persist(rt->base/"ef-vulkan-user.ini");
        rt->saved=now;
    }
}
