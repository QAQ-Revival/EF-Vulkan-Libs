#include "compiler.h"
#include <algorithm>

namespace ef::script {
namespace {
bool contains(const Section &section,std::initializer_list<SV> sequence) {
    return std::search(section.lines.begin(),section.lines.end(),sequence.begin(),sequence.end(),
        [](string line,SV expected) {
            line=lower(std::move(line));
            const auto [key,value]=pair_of(line);
            return (line.find('=')==string::npos?line:key+"="+value)==expected;
        })!=section.lines.end();
}
}

// TTL normally spends one frame waiting for its depth-copy callback before
// choosing its own opaque path. An unsupported callback cannot arrive here.
// Seed only its nonpersistent default. Leave draw/alpha checks, bindings,
// cleanup and all later frame resets under the script's control.
void Compiler::init_translucency(const File &file) {
    if (file.native || file.ns!="efmittl") return;
    for (const auto &rule:program.predicates)
        if (rule.name=="shaderregexefmittldepthcopy") return;
    auto has=[&](SV name,std::initializer_list<SV> sequence) {
        return std::any_of(file.sections.begin(),file.sections.end(),[&](const auto &s) {
            return s.name==name && contains(s,sequence);
        });
    };
    if (!has("constants",{"global locked $version=0.57"}) ||
        !has("constants",{"global $fallback=0"}) ||
        !has("commandlistdraw",{"if $fallback","run=commandlistdrawopaque"}) ||
        !has("commandlistdrawopaque",{"drawindexed=$count, $first, 0"}) ||
        !has("commandlistframereset",{"if $forward_seen","if $lit_seen && $copy_after_lit","$fallback=0","else","$fallback=1"}) ||
        !has("shaderregexefmittldepthcopy",{"post run=commandlistcomposite"})) return;
    const auto id=program.intern("#ttl-opaque-default");
    compile(id,{"constants",{"$fallback=1"}},file.dir);
    program.constants.push_back(id);
    program.stats.opaqueTranslucency=true;
}
} // namespace ef::script
