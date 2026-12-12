#include "vulkan/runtime_state.h"
#include "vulkan/hooks.h"
#include "frame.h"
#include "uid/service.h"
#include "vulkan/slot.h"
#include <Xinput.h>
#include <algorithm>
#include <cstring>

namespace ef::vk {
// Sample only the game's own bound controls, once per game frame.
static WORD gamepad_buttons() {
    // The extended ordinal also reports Guide on compatible XInput
    // providers. Ordinary XInput still supplies the d-pad and thumb keys.
    static const auto state=[]() -> decltype(&XInputGetState) {
        auto module=LoadLibraryExW(L"xinput1_4.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return nullptr;
        auto fn=GetProcAddress(module,MAKEINTRESOURCEA(100));
        if (!fn) fn=GetProcAddress(module,"XInputGetState");
        return reinterpret_cast<decltype(&XInputGetState)>(fn);
    }();
    if (!state) return 0;
    static ULONGLONG retry[XUSER_MAX_COUNT]{};
    const auto tick=GetTickCount64();
    WORD buttons=0;
    for (DWORD i=0;i<XUSER_MAX_COUNT;++i) {
        if (tick<retry[i]) continue;
        XINPUT_STATE sample{};
        if (state(i,&sample)==ERROR_SUCCESS) buttons|=sample.Gamepad.wButtons;
        else retry[i]=tick+2000;
    }
    return buttons;
}
static WORD gamepad_mask(std::string_view key) {
    static const std::map<std::string_view,WORD> buttons={
        {"xb_dpad_up",XINPUT_GAMEPAD_DPAD_UP},{"xb_dpad_down",XINPUT_GAMEPAD_DPAD_DOWN},
        {"xb_dpad_left",XINPUT_GAMEPAD_DPAD_LEFT},{"xb_dpad_right",XINPUT_GAMEPAD_DPAD_RIGHT},
        {"xb_left_thumb",XINPUT_GAMEPAD_LEFT_THUMB},{"xb_right_thumb",XINPUT_GAMEPAD_RIGHT_THUMB},
        {"xb_left_shoulder",XINPUT_GAMEPAD_LEFT_SHOULDER},{"xb_right_shoulder",XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {"xb_a",XINPUT_GAMEPAD_A},{"xb_b",XINPUT_GAMEPAD_B},{"xb_x",XINPUT_GAMEPAD_X},{"xb_y",XINPUT_GAMEPAD_Y},
        {"xb_start",XINPUT_GAMEPAD_START},{"xb_back",XINPUT_GAMEPAD_BACK},{"xb_guide",0x0400}
    };
    auto it=buttons.find(key);
    return it==buttons.end()?0:it->second;
}
static int virtual_key(std::string_view s) {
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
void sample_menu_key(uint64_t now) {
    if (now-rt->lastKeySample<4) return;
    rt->lastKeySample=now;
    DWORD owner=0;
    if (auto window=GetForegroundWindow()) GetWindowThreadProcessId(window,&owner);
    rt->transitions.focus(owner==GetCurrentProcessId());
    if (owner!=GetCurrentProcessId()) {rt->slash={};return;}
    rt->slash.sample((GetAsyncKeyState(VK_OEM_2)&0x8000)!=0);
}
static void present_scripts() {
    auto hwnd=GetForegroundWindow();
    DWORD owner=0;
    if (hwnd) GetWindowThreadProcessId(hwnd,&owner);
    const bool focused=owner==GetCurrentProcessId();
    if (focused) uid::on_frame();
    const auto now=std::chrono::steady_clock::now();
    ef::Frame f;
    f.focused=focused;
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
    if (!focused) rt->slash={};
    else rt->slash.sample((GetAsyncKeyState(VK_OEM_2)&0x8000)!=0);
    const bool menuEdge=rt->slash.pending;
    sampled[VK_OEM_2]=rt->slash.consume()?1:-1;
    std::optional<WORD> gamepad;
    auto pressed=[&](int k) {
        if (!focused || k<=0 || k>255) return false;
        if (!sampled[k]) sampled[k]=(GetAsyncKeyState(k)&0x8000)?1:-1;
        return sampled[k]>0;
    };
    f.pressed=[&](std::string_view chord) {
        while(!chord.empty()) {
            auto end=chord.find_first_of(" \t");
            auto name=chord.substr(0,end);
            if (name.starts_with("xb_")) {
                if (!focused) return false;
                if (!gamepad) gamepad=gamepad_buttons();
                if (!(*gamepad&gamepad_mask(name))) return false;
            } else if (name=="no_modifiers") {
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
    if (rt->hunting.enabled()) {
        const bool control=focused && pressed(VK_CONTROL);
        rt->hunting.advance(rt->frame-1,rt->log,focused,control && pressed(VK_F8),control && pressed(VK_F9));
    }
    if (reload && !rt->reloadKey && !rt->scripts.persist(rt->base/"ef-vulkan-user.ini")) {
        rt->log<<"F10 kept current scripts because pending settings could not be saved"<<std::endl;
    } else if (reload && !rt->reloadKey) {
        rt->kernels.reload();
        rt->graphicsSources.clear();
        for (auto &[_,pipeline]:rt->pipelines) {
            pipeline.custom.clear();
            pipeline.shaderMatches.reset();
        }
        rt->reloadUI.store(true);
        rt->scripts.load(rt->base/"Mods");
        rt->kernels.prewarm(rt->scripts.compute_files());
        rt->activity.configure(rt->scripts);
        rt->uiProbe.configure(rt->base,rt->log);
        rt->hunting.configure(rt->base,rt->log);
        // Every buffer already recorded remains pinned to its own command buffer.
        rt->uploads.clear();
        rt->meshes={};
        auto &stats=rt->scripts.stats();
        uid::configure(rt->base,rt->log);
        if (stats.uidLegacy || stats.uidConflicts) rt->log<<"UID scripts verified="<<stats.uidLegacy
            <<" unrecognised="<<stats.uidConflicts<<'\n';
        rt->log<<"F10 reloaded "<<stats.files<<" scripts nativeEntries="<<stats.nativeEntries
               <<" fallbackPacks="<<stats.fallbackPacks<<std::endl;
        if (stats.opaqueTranslucency) rt->log<<"TTL: opaque fallback from first draw (depth copy unavailable)\n";
        if (stats.fallbackPacks) rt->log<<rt->scripts.diagnostics(8);
    }
    rt->reloadKey=reload;
    const auto before=rt->scripts.stats().keyActivations;
    rt->scripts.present(f);
    if (menuEdge) {
        rt->log<<"Menu shortcut frame="<<rt->frame<<" accepted="<<rt->scripts.stats().keyActivations-before<<std::endl;
        rt->traceMenu=3;
    }
    if (rt->traceMenu) {
        --rt->traceMenu;
        rt->log<<"Menu frame="<<rt->frame<<" items="<<rt->scripts.overlay().size()
               <<" owner="<<rt->scripts.value("$\\local\\modularmenufocus\\owner")<<std::endl;
    }
    rt->activity.publish(rt->scripts,f.time);
    if (now-rt->saved>std::chrono::seconds(2)) {
        rt->scripts.persist(rt->base/"ef-vulkan-user.ini");
        rt->saved=now;
    }
}

void end_frame(char boundary) {
    const auto now=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    const auto last=rt->frameTimes.last;
    rt->metrics.finish_pipelines(rt->frame,last && now>last?now-last:0);
    rt->frameTimes.note(now);
    if (rt->metrics.sampleStart && rt->frame==rt->metrics.sampleStart+1) {
        for (const auto &[key,n]:rt->metrics.samples)
            rt->log<<"passes "<<rt->metrics.sampleStart<<" "<<n[0]<<"/"<<n[1]<<" "<<key<<'\n';
        rt->metrics.samples.clear();
        rt->metrics.sampleStart=0;
        rt->log.flush();
    }
    const bool capture=rt->transitions.finish(rt->frame,boundary,[](const auto &s) {
        rt->log<<"transition frame="<<s.frame<<" by="<<s.boundary<<" focus="<<s.focus
               <<" focusChanged="<<s.focusChange<<" multi="<<s.multi<<" rateChanged="<<s.rateChange
               <<" presents="<<s.presents<<" during="<<s.during<<" batches="<<s.batches
               <<" signalled="<<s.signals<<" paired="<<s.paired<<" unmatched="<<s.unpaired
               <<" mismatches="<<s.mismatches<<" example="<<std::hex<<s.example<<std::dec<<'\n';
    });
    if (rt->uiProbe.enabled()) rt->uiProbe.end_frame(rt->frame,rt->log);
    ++rt->frame;
    if (capture && !rt->metrics.sampleStart) rt->metrics.sampleStart=rt->frame;
    rt->meshes.expire(rt->frame);
    rt->kernels.advance_images(GetTickCount64());
    Timing::Measure timer{rt->metrics.uiCost};
    try { present_scripts(); } catch (...) { rt->log<<"Frame scripts failed"<<std::endl; }
}
void onSetLatencyMarkerNV(PFN_vkSetLatencyMarkerNV next,VkDevice device,VkSwapchainKHR swapchain,const VkSetLatencyMarkerInfoNV *info) {
    next(device,swapchain,info);
    if (device==active.load() && info && info->marker==VK_LATENCY_MARKER_PRESENT_START_NV) {
        std::unique_lock lock(rt->guard);
        if (rt->clock.marker(info->presentID,GetTickCount64())) end_frame('R');
    }
}
} // namespace ef::vk
