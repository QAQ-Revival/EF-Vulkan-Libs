#include "legacy.h"
#include "script/compiler/compiler.h"
#include <algorithm>
#include <iterator>

namespace ef::uid {
namespace {
using script::Section;
using script::SV;
using script::lower;

// These are signatures of commands in one reviewed script, not UI identities.
// In particular the card group repeats several generic quad selectors, two
// of which also occur in the HUD group with a different first index.
enum class Role { Hud, Nickname, MenuFlag, Menu, CardFlag, Card, CardEnd };
struct Rule { SV suffix, hash, count; Role role; };
constexpr Rule selectors[] = {
    {"uid","bc9b5f4c","126",Role::Hud},
    {"uid1","4f69e6b3","114",Role::Hud},
    {"uid1.1","a53d815a","138",Role::Hud},
    {"uid1.2","f073fb8b","120",Role::Hud},
    {"uid2","621e2daa","90",Role::Nickname},
    {"d3609291","d3609291","150",Role::MenuFlag},
    {"uid3","1ad9c553","108",Role::Menu},
    {"9034742c","9034742c","25728",Role::CardFlag},
    {"uid4","efa96139","168",Role::Card},
    {"uid6","efa96139","168",Role::Card},
    {"uid7","6cfd1c7b","96",Role::Card},
    {"uid8","ba8269a1","72",Role::Card},
    {"uid9","802c802e","186",Role::Card},
    {"uid10","d425372f","486",Role::Card},
    {"uid11","6f954ea4","678",Role::Card},
    {"uid12","65476575","294",Role::Card},
    {"uid13","a34f201c","66",Role::Card},
    {"uid14","ba8269a1","72",Role::Card},
    {"uid15","f2cc6fca","246",Role::Card},
    {"uid16","18193bc2","174",Role::Card},
    {"uid17","ba8269a1","72",Role::Card},
    {"uid18","e15a1cda","216",Role::Card},
    {"uid19","affb1ff5","144",Role::Card},
    {"uid20","4f69e6b3","114",Role::Card},
    {"uid21","ccd49b79","228",Role::Card},
    {"uid22","43e21c49","198",Role::Card},
    {"uid5","a53d815a","138",Role::CardEnd},
};

// The Alt+1 chain is an additional signature only. Never edit its commands.
constexpr SV hudShaders[] = {
    "0455377ec18d59bc","f2dc00276bab2d84","01259601012f89c3","7aaa9e1927f020b8",
    "8459ccc3b1316383","c5cac33f8155ae72","dae7c6cdd8a78d51","cb2a56aa177b5db8",
    "7983dd7b33f4a115","bd7427f0206c4436","bb49284d2be9e985","54f066aab750db23",
    "859100cba35137a1","ff33c324551b4b57","cc5af5500ba9fe0e","beaf3b8fd8b166a0",
    "02a264dde3cbe214","542eb43f4390bf99","5dae8bf9552a6d9d","524a724a453fd672",
    "8241579e34ea6fc2","31e6daaf8342d9b6","4c3ebdf5398f9c66","bc279606858d5235",
    "64050c070bcf27b6","839422fe34c864e1","e71174703fcadd53"
};

bool assignment(const Section &s, size_t i, SV key, SV value) {
    const auto [k,v]=script::pair_of(s.lines[i]);
    return k==key && lower(v)==value;
}

bool selector(const Section &s, const Rule &rule) {
    constexpr SV prefix="textureoverride_";
    if (!s.name.starts_with(prefix) || SV(s.name).substr(prefix.size())!=rule.suffix ||
        s.lines.size()<3 || !assignment(s,0,"hash",rule.hash)) return false;
    if (rule.role==Role::Hud)
        return s.lines.size()==4 && assignment(s,1,"match_first_index","18") &&
               assignment(s,2,"match_index_count",rule.count) && assignment(s,3,"handling","skip");
    if (!assignment(s,1,"match_index_count",rule.count)) return false;
    if (rule.role==Role::MenuFlag || rule.role==Role::CardFlag)
        return s.lines.size()==3 && assignment(s,2,rule.role==Role::MenuFlag?"$hideuid":"$hideuid1","1");
    const bool menu=rule.role==Role::Nickname || rule.role==Role::Menu;
    const bool reset=rule.role==Role::Menu || rule.role==Role::CardEnd;
    return s.lines.size()==(reset?6u:5u) &&
           lower(s.lines[2])==(menu?"if $hideuid == 1":"if $hideuid1 == 1") &&
           assignment(s,3,"handling","skip") && lower(s.lines.back())=="endif" &&
           (!reset || assignment(s,4,menu?"$hideuid":"$hideuid1","0"));
}

bool hud(const script::File &file, size_t index) {
    const auto &key=file.sections[index++];
    if (key.name!="keywatermark" || key.lines.size()!=3 || !assignment(key,0,"key","alt 1") ||
        !assignment(key,1,"type","cycle") || !assignment(key,2,"$hide_ui","0,1")) return false;
    for (size_t i=0;i<std::size(hudShaders);++i) {
        const auto &s=file.sections[index++];
        // The original leaves ShaderOverride18 commented out.
        const auto suffix=i?std::to_string(i<17?i+1:i+2):std::string{};
        if (s.name!="shaderoverride"+suffix || s.lines.size()!=3 ||
            !assignment(s,0,"hash",hudShaders[i]) || !assignment(s,1,"allow_duplicate_hash","true") ||
            !assignment(s,2,"run","commandlistuishader")) return false;
    }
    const auto &cmd=file.sections[index];
    return cmd.name=="commandlistuishader" && cmd.lines.size()==3 && lower(cmd.lines[0])=="if $hide_ui == 0" &&
           assignment(cmd,1,"handling","skip") && lower(cmd.lines[2])=="endif";
}

LegacyPlan conflict(SV why) {
    return {LegacyStatus::Conflict,why,{}};
}
}

LegacyPlan classify_legacy(const script::File &file) {
    const auto &sections=file.sections;
    // The INI reader has already lowercased section names and removed comments.
    if (file.native || std::none_of(sections.begin(),sections.end(),[](const Section &s) {
            return s.name.starts_with("textureoverride_uid") || s.name=="keywatermark";
        })) return {};
    // The reviewed file has an implicit INI namespace. An explicit shared
    // namespace can introduce additional writers to its flags.
    if (!file.ns.empty() && !file.ns.ends_with(".ini") && !file.ns.ends_with(".vkini"))
        return conflict("legacy UID namespace may be shared");
    if (sections.size()!=std::size(selectors)+std::size(hudShaders)+3)
        return conflict("unrecognized legacy UID section set");
    const auto &vars=sections.front();
    if (vars.name!="constants" || vars.lines.size()!=4 ||
        !assignment(vars,0,"global $hide_ui","1") || !assignment(vars,1,"global $hideuid","0") ||
        !assignment(vars,2,"global $hideuid1","0") || !assignment(vars,3,"global $hideuid2","0"))
        return conflict("legacy UID flag declarations differ");
    LegacyPlan plan;
    for (size_t i=0;i<std::size(selectors);++i) {
        const auto &rule=selectors[i];
        if (!selector(sections[i+1],rule)) return conflict("legacy UID selector or flag logic differs");
        switch (rule.role) {
        case Role::Hud: plan.skips.push_back({i+1,3,LegacyField::Hud}); break;
        case Role::Nickname: plan.skips.push_back({i+1,3,LegacyField::MenuName}); break;
        case Role::Menu: plan.skips.push_back({i+1,3,LegacyField::Menu}); break;
        case Role::Card: case Role::CardEnd: plan.skips.push_back({i+1,3,LegacyField::Card}); break;
        default: break; // Preserve both flag producers.
        }
    }
    if (!hud(file,1+std::size(selectors))) return conflict("legacy HUD key or shader group differs");
    plan.status=LegacyStatus::Verified;
    return plan;
}
}
