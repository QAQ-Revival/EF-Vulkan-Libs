#include "camera_settings.h"
#include "script/virtual_key.h"
#include <charconv>
#include <cmath>
#include <fstream>
#include <windows.h>

namespace ef::camera {
namespace {
std::string_view trim(std::string_view s) {
    const auto start=s.find_first_not_of(" \t\r");
    return start==s.npos?std::string_view{}:s.substr(start,s.find_last_not_of(" \t\r")-start+1);
}
constexpr const char *names[ActionCount]={"forward","back","left","right","up","down","yaw_left","yaw_right",
    "pitch_up","pitch_down","roll_left","roll_right","zoom_in","zoom_out","faster","slower","reset","lock","toggle"};
constexpr const char *defaults[ActionCount]={"up","down","left","right","prior","next","numpad4","numpad6",
    "numpad8","numpad2","numpad7","numpad9","add","subtract","multiply","divide","numpad5","numpad0",""};

bool speed(std::string_view text,float low,float high,float &out) {
    float value{};
    const auto [end,ec]=std::from_chars(text.data(),text.data()+text.size(),value);
    if (ec!=std::errc{} || end!=text.data()+text.size() || !std::isfinite(value) || value<=low || value>high) return false;
    out=value;
    return true;
}
}

Settings::Settings() {
    for (unsigned a=0;a<ActionCount;++a) keys[a]=virtual_key(defaults[a]);
}

Settings parse_settings(std::string_view text) {
    Settings invalid;
    invalid.valid=false;
    if (text.empty() || text.size()>4096 || text.find('\0')!=text.npos ||
        !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0))
        return invalid;
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    Settings s;
    s.present=true;
    bool section=false;
    unsigned seen{},speeds{};
    while (!text.empty()) {
        const auto end=text.find('\n');
        auto line=trim(text.substr(0,end));
        text.remove_prefix(end==text.npos?text.size():end+1);
        if (line.empty() || line.front()==';' || line.front()=='#') continue;
        if (!section && line=="[camera]") {section=true;continue;}
        const auto eq=line.find('=');
        if (!section || eq==line.npos) return invalid;
        const auto key=trim(line.substr(0,eq)),value=trim(line.substr(eq+1));
        if (key=="enabled") {
            if ((seen&1u<<ActionCount) || (value!="on" && value!="off")) return invalid;
            seen|=1u<<ActionCount;
            s.enabled=value=="on";
            continue;
        }
        constexpr std::string_view speedNames[]={"move_speed","turn_speed","zoom_speed"};
        if (const auto i=std::find(std::begin(speedNames),std::end(speedNames),key)-speedNames;i<3) {
            if (speeds&1u<<i) return invalid;
            speeds|=1u<<i;
            // Metres and degrees per second, and magnification per second.
            const bool ok=i==0?speed(value,0,1000,s.speeds.move):i==1?speed(value,0,720,s.speeds.turn):
                speed(value,1,100,s.speeds.zoom);
            if (!ok) return invalid;
            continue;
        }
        const auto a=unsigned(std::find(std::begin(names),std::end(names),key)-names);
        if (a==ActionCount || (seen&1u<<a)) return invalid;
        seen|=1u<<a;
        if (value=="off") {s.keys[a]=0;continue;}
        // F10 reloads the runtime. 255 is a character with no key on this layout.
        const int code=virtual_key(value);
        if (!code || code==255 || code==VK_F10) return invalid;
        s.keys[a]=code;
        if (a==Toggle) s.toggle=value.starts_with("vk_")?value.substr(3):value;
    }
    if (!section) return invalid;
    for (unsigned a=0;a<ActionCount;++a)
        for (unsigned b=a+1;b<ActionCount;++b) if (s.keys[a] && s.keys[a]==s.keys[b]) return invalid;
    return s;
}

Settings read_settings(const std::filesystem::path &base,const Settings &previous) noexcept {
    auto invalid=[&] {
        auto kept=previous;
        kept.valid=false;
        return kept;
    };
    try {
        const auto path=base/"ef-vulkan-camera.ini";
        std::error_code ec;
        if (!std::filesystem::exists(path,ec)) return ec?invalid():Settings{};
        std::ifstream in(path,std::ios::binary);
        std::array<char,4097> bytes;
        in.read(bytes.data(),bytes.size());
        if (!in.eof() || in.bad()) return invalid();
        auto parsed=parse_settings({bytes.data(),size_t(in.gcount())});
        return parsed.valid?parsed:invalid();
    } catch (...) {return invalid();}
}
}
