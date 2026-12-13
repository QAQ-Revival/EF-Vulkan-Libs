#include "compiler.h"
#include "dxbc_tokens.h"
#include <sstream>

namespace ef::script {
// These replacements keep the original instructions and conditionally
// bypass one discard. The shader graph must separately prove that the
// discarded fragment came from the game's camera fade.
std::optional<FadeRule> fade_rule(const ShaderRule &rule,SV replacement) {
    auto body=dxbc::compact(replacement);
    dxbc::Tokens in{body};
    const auto &pattern=rule.pattern;
    auto has=[&](SV marker) {return pattern.find(marker)!=string::npos;};
    if (!has("(?<discard>") || !has("(?<header>") || !in.take("${header}")) return {};
    FadeRule result;
    if (in.take("${body}")) {
        if (!has("(?<body>") || !has("round_ni") || !has(R"(52\.982918)") ||
            !has("(?<tail>") || has("dcl_output")) return {};
        result.scope=FadeRule::Depth;
    } else if (in.take("${func}")) {
        if (!has("(?<func>") || !has(R"(dcl_output\ho0)") || has(R"(dcl_output\ho1)")) return {};
        if (has("dcl_resource_texture3d") && has("(?=sample_")) result.scope=FadeRule::Volume;
        else if (has(R"(dcl_input_ps\hconstant)") && has("lt.+")) result.scope=FadeRule::Flat;
        else if (has("dcl_resource_structured") && has(R"(linear\hv\d\.xyz)") &&
            has("dcl_input_ps_siv") && has(R"(max\hr)")) result.scope=FadeRule::Structured;
        else return {};
    } else return {};

    string gate;
    auto declared=[&](const string &name) {
        std::istringstream temps(rule.temporaries);
        for (string t;temps>>t;) if ("${"+t+"}"==name) return true;
        return false;
    };
    auto load=[&](u32 &param) {
        string reg;
        u32 index{};
        if (!in.take("ld_indexable(texture1d)(float,float,float,float)") || !in.temporary(reg) || !declared(reg) ||
            (!gate.empty() && gate!=reg) || !in.take(".xyzw,l(") || !in.literal(index) ||
            index>=256 || !in.take(",0),t120.xyzw\\n")) return false;
        gate=reg;param=index*4;
        return true;
    };
    u32 flag{},lane{};
    if (!load(flag) || !in.take("if_z"+gate+".") || !in.component(lane) ||
        !in.take("\\n${discard}endif\\n")) return {};
    result.parameter=flag+lane;
    string declarations="dcl_resource_texture1d(float,float,float,float)t120";
    if (result.scope==FadeRule::Depth && !in.take("${tail}")) return {};
    if (result.scope==FadeRule::Flat || result.scope==FadeRule::Structured) {
        string size,sum;
        u32 slot{};
        if (!load(flag) || !in.take("if_nz"+gate+".") || !in.component(lane) ||
            !in.take("\\nresinfo_indexable(texture2d)(float,float,float,float)") ||
            !in.temporary(size) || !in.take(".xyyy,l(0),t") || !in.literal(slot) || slot>=128 || slot==120 ||
            !in.take(".xyzw\\nadd") || !in.temporary(sum) || !declared(sum) || !declared(size) ||
            !in.take(".x,"+size+".x,"+size+".y\\nif_nz"+sum+".x\\ndiscard_zl(0)\\nendif\\nendif\\n")) return {};
        result.maskSwitch=int(flag+lane);
        result.maskSlot=int(slot);
        declarations+="dcl_resource_texture2d(float,float,float,float)t"+std::to_string(slot);
    }
    if (!in.text.empty() || dxbc::compact(rule.declarations)!=declarations) return {};
    return result;
}
} // namespace ef::script
