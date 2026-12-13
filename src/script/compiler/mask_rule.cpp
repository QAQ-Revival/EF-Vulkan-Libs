#include "compiler.h"
#include <algorithm>
#include <sstream>

namespace ef::script {
namespace {
string compact(SV value) {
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
}

// Decode a guarded DXBC texel fetch, retaining each temporary's data
// dependencies. Additional instructions must never disappear silently.
std::optional<MaskRule> mask_rule(const ShaderRule &rule,SV replacement) {
    if (rule.pattern.find("(?<header>")==string::npos && rule.pattern.find("(?P<header>")==string::npos)
        return {};
    auto body=compact(replacement);
    Tokens in{body};
    MaskRule m;
    string gate,size,uv,texel;
    u32 input{};
    if (!in.take("${header}")) return {};
    in.take("\\n");
    if (!in.take("ld_indexable(texture1d)(float,float,float,float)") || !in.temporary(gate) ||
        !in.take(".xyzw,l(") || !in.literal(m.parameter) || m.parameter>=256 ||
        !in.take(",0),t120.xyzw\\neq"+gate+".") || !in.component(m.lane)) return {};
    const auto param=gate+"."+string(1,"xyzw"[m.lane]);
    if (!in.take(","+param+",l(") || !in.literal(m.value) || !std::isfinite(m.value) ||
        !in.take(")\\nif_nz"+param+"\\nresinfo_indexable(texture2d)(float,float,float,float)") ||
        !in.temporary(size) || !in.take(".xy,l(0),t") || !in.literal(m.slot) || m.slot>=128 || m.slot==120 ||
        !in.take(".xyzw\\nadd"+size+".z,"+size+".x,"+size+".y\\nif_nz"+size+".z\\nfrc") ||
        !in.temporary(uv) || !in.take(".xy,v") || !in.literal(input) || !input || input>16 ||
        !in.take(".xyxx\\nmul"+uv+".xy,"+uv+".xyxx,"+size+".xyxx\\nftou"+uv+".xy,"+uv+
                 ".xyxx\\nmov"+uv+".zw,l(0,0,0,0)\\nld_indexable(texture2d)(float,float,float,float)") ||
        !in.temporary(texel) || !in.take(".") || !in.component(m.channel) ||
        !in.take(","+uv+".xyzz,t"+std::to_string(m.slot)+".xyzw\\nlt"+texel+".x,"+
                 texel+"."+string(1,"xyzw"[m.channel])+",l(") ||
        !in.literal(m.threshold) || !std::isfinite(m.threshold) ||
        !in.take(")\\ndiscard_nz"+texel+".x\\nendif\\nendif")) return {};
    in.take("\\n");
    if (!in.text.empty() || size==uv) return {};
    std::istringstream names(rule.temporaries);
    std::vector<string> declared;
    for (string name;names>>name;) declared.push_back("${"+name+"}");
    for (auto *id:{&gate,&size,&uv,&texel})
        if (std::find(declared.begin(),declared.end(),*id)==declared.end()) return {};
    const string a="dcl_resource_texture1d(float,float,float,float)t120";
    const auto b="dcl_resource_texture2d(float,float,float,float)t"+std::to_string(m.slot);
    const auto declarations=compact(rule.declarations);
    if (declarations!=a+b && declarations!=b+a) return {};
    m.location=input-1;
    return m;
}
} // namespace ef::script
