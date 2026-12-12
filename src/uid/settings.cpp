#include "settings.h"
#include <array>
#include <fstream>
#include <windows.h>

namespace ef::uid {
namespace {
std::string_view trim(std::string_view s) {
    const auto start=s.find_first_not_of(" \t\r");
    return start==s.npos?std::string_view{}:s.substr(start,s.find_last_not_of(" \t\r")-start+1);
}
constexpr Settings invalid{0,0,false};
}

Settings parse_settings(std::string_view text) {
    if (text.empty() || text.size()>4096 || text.find('\0')!=text.npos ||
        !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0))
        return invalid;
    Settings settings;
    bool section=false;
    unsigned seen=0;
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    while (!text.empty()) {
        const auto end=text.find('\n');
        auto line=text.substr(0,end);
        text.remove_prefix(end==text.npos?text.size():end+1);
        line=trim(line);
        if (line.empty() || line.front()==';' || line.front()=='#') continue;
        if (!section && line=="[uid]") {section=true;continue;}
        const auto eq=line.find('=');
        if (!section || eq==line.npos) return invalid;
        const auto key=trim(line.substr(0,eq)),value=trim(line.substr(eq+1));
        const auto target=key=="watermark"?Target::Watermark:key=="menu"?Target::Menu:
                          key=="card"?Target::Card:Target::Other;
        const auto bit=unsigned(target);
        if (!bit || (seen&bit)) return invalid;
        seen|=bit;
        if (value=="inherit") continue;
        if (value!="hide" && value!="show") return invalid;
        settings.controlled|=bit;
        if (value=="hide") settings.hidden|=bit;
    }
    return seen==7?settings:invalid;
}

Settings read_settings(const std::filesystem::path &base) noexcept {
    try {
        const auto path=base/"ef-vulkan-uid.ini";
        std::error_code ec;
        if (!std::filesystem::exists(path,ec)) return ec?invalid:Settings{};
        std::ifstream in(path,std::ios::binary);
        std::array<char,4097> bytes;
        in.read(bytes.data(),bytes.size());
        if (!in.eof() || in.bad()) return invalid;
        return parse_settings({bytes.data(),size_t(in.gcount())});
    } catch (...) {return invalid;}
}
}
