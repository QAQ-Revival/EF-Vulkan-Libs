#include "compiler.h"
#include "dxbc_tokens.h"
#include <sstream>

namespace ef::script {
std::optional<NormalGate> normal_gate(const ShaderRule &rule,SV replacement) {
    const auto body=dxbc::compact(replacement);
    dxbc::Tokens in{body};
    if (dxbc::compact(rule.declarations)!="dcl_resource_texture1d(float,float,float,float)t120") return {};
    u32 row{},lane{};
    float value{};
    string tmp;
    if (!in.take("${prefix}ld_indexable(texture1d)(float,float,float,float)") || !in.temporary(tmp) ||
        !in.take(".xyzw,l(") || !in.literal(row) || row>=256 || !in.take(",0,0,0),t120.xyzw\\neq"+tmp+".") ||
        !in.component(lane)) return {};
    const auto reg=tmp+"."+string(1,"xyzw"[lane]);
    if (!in.take(","+reg+",l(") || !in.literal(value) || !std::isfinite(value) ||
        !in.take(")\\nor${flag}.${lane},${flag}.${lane},"+reg)) return {};
    in.take("\\n");
    if (!in.text.empty()) return {};
    bool declared=false;
    std::istringstream names(rule.temporaries);
    for (string n;names>>n;) if (tmp=="${"+n+"}") declared=true;
    if (!declared) return {};
    auto at=rule.pattern.find("(?P<prefix>");
    if (at==SV::npos) at=rule.pattern.find("(?<prefix>");
    if (!at || at==SV::npos) return {};
    auto expression=SV(rule.pattern).substr(at);
    for (auto marker:{"<flag>","<lane>",R"(l\(0\.500000\))",R"(cb3\[)","dp2","sqrt","movc","<normal>","<base_normal>"})
        if (expression.find(marker)==SV::npos) return {};
    auto header=rule.pattern.substr(0,at);
    for (auto marker:{"dcl_constantbuffer CB2","dcl_constantbuffer CB3","dcl_input ","dcl_output_siv","position","dcl_output o"})
        if (header.find(marker)==string::npos) return {};
    return NormalGate{row*4+lane,value,std::move(header)};
}
} // namespace ef::script
