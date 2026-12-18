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

Instruction Compiler::translucent_draw(SV value) {
    const auto fields=split(value);
    if ((fields.size()!=4 && fields.size()!=7) ||
        std::any_of(fields.begin(),fields.end(),[](const auto &field){return field.empty();}))
        throw Fault{"expected count, first, base, alpha and optional mask, channel, invert"};
    Id mask=none,flags=0;
    if (fields.size()==7) {
        if (!fields[4].starts_with("resource") || fields[4].size()==8 ||
            fields[4].find_first_of(" []<>")!=string::npos) throw Fault{"expected a mask resource"};
        if (fields[5].size()!=1 || fields[5][0]<'0' || fields[5][0]>'3' ||
            (fields[6]!="0" && fields[6]!="1")) throw Fault{"invalid mask channel or inversion"};
        mask=resolve(fields[4]);
        flags=Id(fields[5][0]-'0')|(fields[6]=="1"?4u:0u);
    }
    std::array<Id,5> args{};
    for (size_t i=0;i<4;++i) args[i]=expression(fields[i]);
    program.args.push_back(args);
    program.stats.features.translucentDraws=true;
    return {Op::NativeTranslucent,Id(program.args.size()-1),mask,flags};
}

// TTL normally spends one frame waiting for its depth-copy callback before
// choosing its own opaque path. The copy may occur in a different recording.
// Seed only its nonpersistent default. Leave draw/alpha checks, bindings,
// cleanup and all later frame resets under the script's control.
void Compiler::init_translucency(const File &file) {
    if (file.native || file.ns!="efmittl") return;
    for (const auto &rule:program.predicates)
        if (rule.name=="shaderregexefmittldepthcopy" && !rule.compositePoint) return;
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
    // Tag the existing indexed command only. Alpha zero, absent masks and
    // wrapper cleanup continue to use the original script's control flow.
    auto &draw=program.lists.at(resolve("commandlistdrawopaque")).code;
    if (draw.empty() || draw.front().op!=Op::Draw) return;
    draw.front().op=Op::Translucent;
    program.translucency={resolve("resourcemask"),resolve("$alpha"),resolve("$mask_channel"),
                          resolve("$mask_invert"),resolve("$vs_kind")};

    // An explicitly provided offscreen recorder may select only the guarded
    // translucent branch. Keep the unconditional fully opaque call untouched.
    if (!has("commandlistdraw",{"run=commandlistcapture"}) ||
        !has("commandlistcapture",{"run=customshadercaptureback","run=customshadercapturefront"}) ||
        !has("commandlistcapture",{"run=customshaderalphaback","run=customshaderalphafront"}) ||
        !has("commandlistcomposite",{"run=customshadercomposite"}) ||
        !std::any_of(program.predicates.begin(),program.predicates.end(),
                     [](const auto &rule){return rule.name=="shaderregexefmittldepthcopy" && rule.compositePoint;})) return;
    for (auto name:{"customshaderfillmask","customshadercaptureback","customshadercapturefront",
                    "customshaderglowback","customshaderglowfront","customshaderalphaback",
                    "customshaderalphafront","customshadercomposite"}) {
        auto it=program.lists.find(resolve(name));
        if (it==program.lists.end() || !it->second.graphics || it->second.graphics->unsupported ||
            it->second.graphics->target.route!=TargetRoute::Resource) return;
    }
    auto &code=program.lists.at(resolve("commandlistdraw")).code;
    const auto fallback=resolve("$fallback"),opaque=resolve("commandlistdrawopaque");
    Instruction *call=nullptr;
    for (size_t i=1;i<code.size();++i) {
        auto &test=code[i-1],&next=code[i];
        if (test.op!=Op::Branch || test.c || next.op!=Op::Call || next.a!=opaque || next.c!=Inherit) continue;
        const auto &expr=program.exprs[test.a];
        if (expr.op!=Code::Value || expr.a!=fallback) continue;
        if (call) return;
        call=&next;
    }
    if (!call) return;
    *call={Op::CaptureOrOpaque,opaque,resolve("commandlistcapture")};
    program.translucency.composite=resolve("commandlistcomposite");
    program.stats.nativeTranslucency=true;
}
} // namespace ef::script
