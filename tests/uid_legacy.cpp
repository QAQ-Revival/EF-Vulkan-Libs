#include "uid/legacy.h"
#include "script/compiler/compiler.h"
#include <algorithm>
#include <iostream>
#include <fstream>

using namespace ef::uid;
using ef::script::File;
using ef::script::Section;
using std::string;

#define CHECK(x) do { if (!(x)) { std::cerr<<"check failed at "<<__LINE__<<": "<<#x<<"\n"; return 1; } } while (0)

// No installed Mod or known directory name is needed by this test.
static File fixture() {
    File file{"mods\\group\\renamed\\sample.ini"};
    auto &s=file.sections;
    s.push_back({"constants",{"global $hide_UI=1","global $HIDEUID=0","global $HIDEUID1=0","global $HIDEUID2=0"}});
    auto rule=[&](string id,string hash,int count,std::initializer_list<string> commands) {
        Section item{"textureoverride_"+id,{"hash = "+hash}};
        if (s.size()<=4) item.lines.push_back("match_first_index=18");
        item.lines.push_back("match_index_count = "+std::to_string(count));
        item.lines.insert(item.lines.end(),commands);
        s.push_back(std::move(item));
    };
    rule("uid","BC9B5F4C",126,{"handling=skip"});
    rule("uid1","4f69e6b3",114,{"handling = SKIP"});
    rule("uid1.1","a53d815a",138,{"handling=skip"});
    rule("uid1.2","f073fb8b",120,{"handling=skip"});
    rule("uid2","621e2daa",90,{"if $HIDEUID == 1","handling=skip","endif"});
    rule("d3609291","d3609291",150,{"$HIDEUID = 1"});
    rule("uid3","1ad9c553",108,{"if $HIDEUID == 1","handling=skip","$HIDEUID = 0","endif"});
    rule("9034742c","9034742c",25728,{"$HIDEUID1 = 1"});
    struct Card { int id; const char *hash; int count; };
    for (auto c:std::initializer_list<Card>{
        {4,"efa96139",168},{6,"efa96139",168},{7,"6cfd1c7b",96},{8,"ba8269a1",72},
        {9,"802c802e",186},{10,"d425372f",486},{11,"6f954ea4",678},{12,"65476575",294},
        {13,"a34f201c",66},{14,"ba8269a1",72},{15,"f2cc6fca",246},{16,"18193bc2",174},
        {17,"ba8269a1",72},{18,"e15a1cda",216},{19,"affb1ff5",144},{20,"4f69e6b3",114},
        {21,"ccd49b79",228},{22,"43e21c49",198}})
        rule("uid"+std::to_string(c.id),c.hash,c.count,{"if $HIDEUID1 == 1","handling=skip","endif"});
    rule("uid5","a53d815a",138,{"if $HIDEUID1 == 1","handling=skip","$HIDEUID1 = 0","endif"});
    s.push_back({"keywatermark",{"key = alt 1","type = cycle","$hide_UI = 0,1"}});
    unsigned shader=0;
    for (string hash:{"0455377ec18d59bc","f2dc00276bab2d84","01259601012f89c3","7aaa9e1927f020b8",
        "8459ccc3b1316383","c5cac33f8155ae72","dae7c6cdd8a78d51","cb2a56aa177b5db8",
        "7983dd7b33f4a115","bd7427f0206c4436","bb49284d2be9e985","54f066aab750db23",
        "859100cba35137a1","ff33c324551b4b57","cc5af5500ba9fe0e","beaf3b8fd8b166a0",
        "02a264dde3cbe214","542eb43f4390bf99","5dae8bf9552a6d9d","524a724a453fd672",
        "8241579e34ea6fc2","31e6daaf8342d9b6","4c3ebdf5398f9c66","bc279606858d5235",
        "64050c070bcf27b6","839422fe34c864e1","e71174703fcadd53"}) {
        if (++shader==18) ++shader;
        s.push_back({"shaderoverride"+(shader==1?string{}:std::to_string(shader)),
                     {"hash="+hash,"allow_duplicate_hash=true","run = CommandListUIShader"}});
    }
    s.push_back({"commandlistuishader",{"if $hide_UI == 0","handling=skip","endif"}});
    return file;
}

static bool conflict(const File &file) {
    auto plan=classify_legacy(file);
    return plan.status==LegacyStatus::Conflict && !plan.reason.empty() && plan.skips.empty();
}

int main() {
    const auto source=fixture();
    const auto mods=std::filesystem::path("uid-legacy-case/Mods");
    std::filesystem::create_directories(mods);
    {
        std::ofstream out(mods/"sample.ini");
        for (auto &section:source.sections) {
            out<<'['<<section.name<<"]\n";
            for (auto &line:section.lines) out<<line<<'\n';
        }
    }
    ef::Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().uidLegacy==1 && vm.stats().uidConflicts==0);
    auto skip=[&](unsigned mask,unsigned hash,unsigned count,unsigned first=0,unsigned hidden=0) {
        ef::Input draw{hash,count,first};
        draw.uidControlled=mask;
        draw.uidHidden=hidden;
        return vm.execute(draw).skip;
    };
    CHECK(skip(0,0xbc9b5f4c,126,18) && !skip(1,0xbc9b5f4c,126,18));
    CHECK(skip(4,0xbc9b5f4c,126,18));
    skip(2,0xd3609291,150);
    CHECK(skip(2,0x621e2daa,90) && !skip(2,0x1ad9c553,108));
    CHECK(!skip(0,0x621e2daa,90));
    skip(4,0x9034742c,25728);
    CHECK(!skip(4,0xefa96139,168) && !skip(4,0xa53d815a,138));
    CHECK(!skip(0,0xefa96139,168));
    skip(0,0x9034742c,25728);
    CHECK(skip(0,0xefa96139,168));
    // Simulate a missing final draw in each group. Only a confirmed
    // native hide can suppress that terminal draw. Show and inherit
    // must leave the original cross-frame behaviour intact.
    for (unsigned hidden:{0u,1u,2u,4u,6u,7u}) {
        for (unsigned mask:{0u,2u,4u,7u}) {
            skip(mask,0xd3609291,150,0,hidden);
            skip(mask,0x9034742c,25728,0,hidden);
            CHECK(skip(mask,0x621e2daa,90));
            vm.present();
            CHECK(skip(0,0x621e2daa,90)==!(mask&hidden&2));
            CHECK(skip(0,0xefa96139,168)==!(mask&hidden&4));
            skip(0,0x1ad9c553,108);
            skip(0,0xa53d815a,138);
        }
    }
    skip(8,0xd3609291,150);
    CHECK(!skip(8,0x621e2daa,90) && skip(8,0x1ad9c553,108));
    skip(16,0xd3609291,150);
    CHECK(skip(16,0x621e2daa,90) && skip(16,0x1ad9c553,108));
    CHECK(!vm.stats().errors);
    const auto plan=classify_legacy(source);
    CHECK(plan.status==LegacyStatus::Verified && plan.reason.empty() && plan.skips.size()==25);
    for (size_t i=0;i<plan.skips.size();++i) {
        auto location=plan.skips[i];
        // Four watermarks, the menu name and ID, then the card consumers.
        CHECK(location.section==(i<5?i+1:i==5?7:i+3) && location.line==3);
        CHECK(location.field==(i<4?LegacyField::Hud:i==4?LegacyField::MenuName:i==5?LegacyField::Menu:LegacyField::Card));
        const auto &lines=source.sections.at(location.section).lines;
        auto [key,value]=ef::script::pair_of(lines.at(location.line));
        CHECK(key=="handling" && ef::script::lower(value)=="skip");
    }
    CHECK(std::none_of(plan.skips.begin(),plan.skips.end(),[](LegacySkip p) {
        return p.section==6 || p.section==8 || p.section>=28; // No flag producers or HUD commands.
    }));

    auto file=source;
    file.ns="other\\locations\\moved.vkini";
    CHECK(classify_legacy(file).status==LegacyStatus::Verified);
    file.ns="shared\\ui";
    CHECK(conflict(file));
    file=source;
    file.native=true;
    CHECK(classify_legacy(file).status==LegacyStatus::Unrelated && classify_legacy(file).skips.empty());
    File other{"custom"};
    other.sections.push_back(source.sections[1]);
    other.sections.front().name="textureoverride_another";
    CHECK(classify_legacy(other).status==LegacyStatus::Unrelated && classify_legacy(other).skips.empty());

    file=source;
    file.sections.push_back(other.sections.front());
    CHECK(conflict(file));
    file=source;
    std::swap(file.sections[10],file.sections[9]); // same hash and count
    CHECK(conflict(file));
    file=source;
    file.sections[7].lines[3]="post handling = skip";
    CHECK(conflict(file));
    for (size_t i=0;i<source.sections.size();++i) {
        file=source;
        file.sections.erase(file.sections.begin()+i);
        CHECK(conflict(file));
        file=source;
        file.sections[i].name+="_changed";
        CHECK(conflict(file));
        file=source;
        file.sections[i].lines.push_back("$other = 1");
        CHECK(conflict(file));
        for (size_t j=0;j<source.sections[i].lines.size();++j) {
            file=source;
            file.sections[i].lines[j]+="0";
            CHECK(conflict(file));
        }
    }
    return 0;
}
