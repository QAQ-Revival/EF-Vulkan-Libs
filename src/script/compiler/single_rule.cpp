#include "compiler.h"
#include "dxbc_tokens.h"

namespace ef::script {
namespace {
bool cutout(dxbc::Tokens &in,SingleRule &rule) {
    string uv,g,size,sum,mask;
    u32 row{},lane{},slot{};
    if (!in.take("mov") || !in.temporary(uv) || !in.take(".xyzw,${texcoordreg}\\n") ||
        !in.take("ld_indexable(texture1d)(float,float,float,float)") || !in.temporary(g) ||
        !in.take(".xyzw,l(") || !in.literal(row) || row>=256 || !in.take(",0),t120.xyzw\\nif_nz"+g+".") ||
        !in.component(lane) || !in.take("\\nresinfo_indexable(texture2d)(float,float,float,float)") ||
        !in.temporary(size) || !in.take(".xyyy,l(0),t") || !in.literal(slot) || slot>=128 || slot==120 ||
        !in.take(".xyzw\\nadd") || !in.temporary(sum) ||
        !in.take(".x,"+size+".x,"+size+".y\\nif_nz"+sum+".x\\nmul"+size+".xyyy,"+size+
            ".xyyy,"+uv+".xyyy%1\\nmov"+size+".zw,l(0,0)\\nftoi"+size+".xyyy,"+size+
            ".xyyy\\nld_aoffimmi_indexable(1,1,1)(texture2d)(float,float,float,float)") || !in.temporary(mask))
        return false;
    const auto t="t"+std::to_string(slot)+".xyzw";
    if (!in.take(".xyzw,"+size+".xy,"+t+"\\nif_z"+mask+
        ".w\\nsample_indexable(texture2d)(float,float,float,float)"+mask+".xyzw,"+uv+".xy,"+t+
        ",s0\\nendif\\nlt"+size+".x,"+mask+".w,l(1.0)\\nif_nz"+size+
        ".x\\ndiscard_zl(0)\\nendif\\nendif\\nendif\\n")) return false;
    rule.maskSwitch=int(row*4+lane);
    rule.maskSlot=int(slot);
    return true;
}
}

std::optional<SingleRule> single_rule(const ShaderRule &rule,SV replacement) {
    auto has=[&](SV token){return rule.pattern.find(token)!=string::npos;};
    if (!has("dcl_resource_texture2d") || !has(R"(dcl_output\ho0)") ||
        has(R"(dcl_output\ho1)") || !has("discard_nz") ||
        !has("(?<body>") || !has("(?<output>")) return {};
    const auto body=dxbc::compact(replacement);
    dxbc::Tokens in{body};
    string flag,size,sum;
    u32 row{},lane{},slot{};
    if (!in.take("${header}ld_indexable(texture1d)(float,float,float,float)") || !in.temporary(flag) ||
        !in.take(".x,l(") || !in.literal(row) || row>=256 || !in.take(",0),t120.") || !in.component(lane) ||
        !in.take(string(3,"xyzw"[lane])+"\\nne"+flag+".x,"+flag+".x,l(0.000000)\\n") ||
        !in.take("resinfo_indexable(texture2d)(float,float,float,float)") || !in.temporary(size) ||
        !in.take(".xyyy,l(0),t") || !in.literal(slot) || slot>=128 || slot==120 ||
        !in.take(".xyzw\\nand"+size+".xyzw,"+size+".xyzw,"+flag+".xxxx\\nadd") || !in.temporary(sum) ||
        !in.take(".x,"+size+".x,"+size+".y\\nif_nz"+sum+".x\\n")) return {};
    SingleRule result{};
    result.source=slot;
    result.when=row*4+lane;
    auto route=[&](const string &name) {
        return has("(?<"+name+"head>sample") && has("(?<"+name+"tail>") &&
               in.take("${"+name+"head}t"+std::to_string(slot)+"${"+name+"tail}else\\n${"+name+"}endif\\n");
    };
    if (route("diffuse")) {
        result.role=SingleShadow::Diffuse;
        if (!cutout(in,result)) return {};
    } else if (route("discardmap")) result.role=SingleShadow::Discard;
    else return {};
    if (!in.take("${body}${output}") || !in.text.empty()) return {};
    const string ini="dcl_resource_texture1d(float,float,float,float)t120";
    const string tex="dcl_resource_texture2d(float,float,float,float)t";
    auto declarations=ini+tex+std::to_string(slot);
    const auto actual=dxbc::compact(rule.declarations);
    // Some discard-only groups reserve an unused cutout slot.
    if (result.maskSlot>=0) declarations+=tex+std::to_string(result.maskSlot);
    else if (actual.starts_with(declarations+tex)) {
        const auto extra=number(SV(actual).substr(declarations.size()+tex.size()));
        if (extra>=0 && extra<128 && extra!=120 && u32(extra)!=slot) return result;
    }
    return declarations==actual?std::optional(result):std::nullopt;
}
} // namespace ef::script
