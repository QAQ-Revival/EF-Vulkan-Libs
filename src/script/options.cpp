#include "options.h"
#include "efmi/rules.h"
#include "syntax.h"
#include <array>
#include <fstream>
#include <optional>
#include <set>
#include <cwctype>
#include <windows.h>

namespace ef {
namespace {
// Whole small UTF-8 file without NUL or BOM, or nothing.
std::optional<std::string> read_small(const std::filesystem::path &file) {
    std::array<char,4097> bytes;
    std::ifstream in(file,std::ios::binary);
    in.read(bytes.data(),bytes.size());
    if (!in.eof() || in.bad() || !in.gcount() ||
        !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(in.gcount()),nullptr,0)) return {};
    std::string text(bytes.data(),size_t(in.gcount()));
    if (text.find('\0')!=text.npos) return {};
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0,3);
    return text;
}

// Same folding as package names: lower case, '/' separators.
std::string fold(std::string_view value) {
    const int n=MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),nullptr,0);
    std::wstring wide(size_t(n),L'\0');
    MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),wide.data(),n);
    for (auto &c:wide) c=c==L'\\'?L'/':wchar_t(::towlower(c));
    const int m=WideCharToMultiByte(CP_UTF8,0,wide.data(),int(wide.size()),nullptr,0,nullptr,nullptr);
    std::string result(size_t(m),'\0');
    WideCharToMultiByte(CP_UTF8,0,wide.data(),int(wide.size()),result.data(),m,nullptr,nullptr);
    while (!result.empty() && result.back()=='/') result.pop_back();
    return result;
}

// [lod0] lines of <pack folder relative to Mods> = on|off. Packs not listed are on.
void read_lod0(const std::filesystem::path &base,NativeOptions &selected,const NativeOptions &previous) {
    const auto file=base/"ef-vulkan-lod0.ini";
    std::error_code ec;
    if (!std::filesystem::exists(file,ec) && !ec) return;
    auto fail=[&] {selected.lod0Off=previous.lod0Off;selected.lod0Valid=false;};
    const auto text=read_small(file);
    if (!text) return fail();
    std::string_view rest=*text;
    bool section=false;
    std::set<std::string> seen,off;
    while (!rest.empty()) {
        const auto end=rest.find('\n');
        auto line=script::trim(rest.substr(0,end));
        rest.remove_prefix(end==rest.npos?rest.size():end+1);
        if (line.empty() || line.front()==';' || line.front()=='#') continue;
        if (!section && line=="[lod0]") {section=true;continue;}
        const auto eq=line.rfind('=');
        if (!section || eq==line.npos) return fail();
        const auto key=fold(script::trim(line.substr(0,eq))),value=script::trim(line.substr(eq+1));
        if (key.empty() || (value!="on" && value!="off") || !seen.insert(key).second) return fail();
        if (value=="off") off.insert(key);
    }
    selected.lod0Off=std::move(off);
}

NativeOptions read_native(const std::filesystem::path &base,const NativeOptions &previous) {
    const auto file=base/"ef-vulkan-options.ini";
    std::error_code ec;
    if (!std::filesystem::exists(file,ec) && !ec) return {};
    auto invalid=[&] {
        auto saved=previous;
        saved.valid=false;
        return saved;
    };
    std::array<char,4097> bytes;
    std::ifstream in(file,std::ios::binary);
    in.read(bytes.data(),bytes.size());
    if (!in.eof() || in.bad() || !in.gcount() ||
        !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(in.gcount()),nullptr,0)) return invalid();
    std::string_view text(bytes.data(),size_t(in.gcount()));
    if (text.find('\0')!=text.npos) return invalid();
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    NativeOptions selected;
    bool section=false;
    std::set<std::string> seen;
    while (!text.empty()) {
        const auto end=text.find('\n');
        auto line=script::trim(text.substr(0,end));
        text.remove_prefix(end==text.npos?text.size():end+1);
        if (line.empty() || line.front()==';' || line.front()=='#') continue;
        if (!section && line=="[native]") {section=true;continue;}
        const auto eq=line.find('=');
        if (!section || eq==line.npos) return invalid();
        const auto key=script::trim(line.substr(0,eq)),value=script::trim(line.substr(eq+1));
        if (!seen.insert(key).second) return invalid();
        if (key=="hud_key") {
            if (value=="off") continue;
            if (value!="f6" && value!="f7" && value!="f8" && value!="f9") return invalid();
            selected.hudKey=value;
            continue;
        }
        if (value!="on" && value!="off") return invalid();
        const bool enabled=value=="on";
        if (key=="glow") selected.glow=enabled;
        else if (key=="rain") selected.rain=enabled;
        else if (key=="translucency") selected.translucency=enabled;
        else if (key=="menu") selected.menu=enabled;
        else if (key=="proportions") selected.proportions=enabled;
        else if (key=="no_fade") selected.noFade=enabled;
        else if (key=="radial_blur") selected.radialBlur=enabled;
        else if (key=="lod0") selected.lod0=enabled;
        else return invalid();
    }
    return seen.empty()?invalid():selected;
}
}

NativeOptions read_options(const std::filesystem::path &base,const NativeOptions &previous) {
    auto selected=read_native(base,previous);
    read_lod0(base,selected,previous);
    return selected;
}
}
