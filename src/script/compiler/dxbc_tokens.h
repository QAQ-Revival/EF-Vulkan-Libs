#pragma once
#include "efmi/rules.h"
#include "script/syntax.h"

namespace ef::script::dxbc {
inline string compact(SV value) {
    string out;
    for (auto c:value) if (c!=' ' && c!='\t' && c!='\r') out+=c;
    return out;
}

struct Tokens {
    SV text;
    bool take(SV prefix) {
        if (!text.starts_with(prefix)) return false;
        text.remove_prefix(prefix.size());
        return true;
    }
    bool temporary(string &name) {
        if (!take("${")) return false;
        auto end=text.find('}');
        if (!end || end==SV::npos) return false;
        name="${"+string(text.substr(0,end))+"}";
        text.remove_prefix(end+1);
        return true;
    }
    template<class T> bool literal(T &result) {
        auto last=text.data()+text.size();
        auto parsed=std::from_chars(text.data(),last,result);
        if (parsed.ec!=std::errc{}) return false;
        text.remove_prefix(parsed.ptr-text.data());
        return true;
    }
    bool component(u32 &lane) {
        if (text.empty()) return false;
        auto i=SV("xyzw").find(text.front());
        if (i==SV::npos) return false;
        lane=u32(i);text.remove_prefix(1);
        return true;
    }
};
} // namespace ef::script::dxbc
