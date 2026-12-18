#include "uid/visibility.h"
#include <array>
#include <initializer_list>
#include <limits>

namespace {
using namespace ef::uid;
using Name=std::u16string_view;

Target target(std::initializer_list<Name> path) {
    return identify({path.begin(),path.size()});
}
bool same(Display a,Display b) {
    return a.limit==b.limit && a.culled==b.culled;
}
bool round_trip(Display original) {
    Visibility state;
    if (state.owned() || !same(state.update(original,false),original)) return false;
    const auto hidden=state.update(original,true);
    if (!same(hidden,{0,true}) || state.owned()!=(original.limit!=0 || !original.culled)) return false;
    if (!same(state.update(hidden,true),hidden)) return false;
    if (!same(state.update(hidden,false),original) || state.owned()) return false;
    return same(state.update({0,true},false),{0,true});
}
}

int main() {
    using namespace ef::uid;
    static_assert(unsigned(Target::Other)==0 && unsigned(Target::Watermark)==1 &&
                  unsigned(Target::Menu)==2 && unsigned(Target::Card)==4);
    constexpr std::array<Name,6> path{u"Text",u"TextNode",u"Main",u"UIDPanelPanel",u"UIRoot",u"UINode"};
    if (identify(path)!=Target::Watermark ||
        target({u"Text",u"TextNode",u"Main",u"UIDPanelPanel",u"UIRoot",u"UINode",u"Scene"})!=Target::Watermark) return 1;
    for (size_t i=0;i<path.size();++i) {
        if (identify(std::span(path).first(i))!=Target::Other) return 2;
        auto wrong=path;
        wrong[i]=u"Other";
        if (identify(wrong)!=Target::Other) return 3;
    }
    if (target({u"Text",u"PingCon",u"TextNode",u"Main",u"UIDPanelPanel",u"UIRoot",u"UINode"})!=Target::Other ||
        target({u"ManagerNumber",u"PingCon"})!=Target::Other) return 4;
    if (target({u"ManagerNumber"})!=Target::Menu || target({u"PlayerUidTxt"})!=Target::Card ||
        target({u"ManagerNumber",u"WatchPanel"})!=Target::Menu ||
        target({u"PlayerUidTxt",u"PersonalInfoNode"})!=Target::Card) return 5;
    for (auto leaf:{u"ManagerName",u"PingCon",u"DelayText",u"MsText",
                    u"ManagerNumberExtra",u"PlayerUidTxt(Clone)",u"playeruidtxt",u""})
        if (target({leaf,u"PersonalInfoNode",u"WatchPanel"})!=Target::Other) return 6;
    for (auto leaf:{u"NameText",u"NameTxt"}) {
        if (target({leaf,u"PersonalInfoNode",u"WatchPanel"})!=Target::CardName ||
            target({leaf,u"Panel",u"WatchPanel"})!=Target::MenuName ||
            target({leaf,u"MessagePanel"})!=Target::Other ||
            target({leaf,u"PingCon",u"WatchPanel"})!=Target::Other) return 20;
    }
    if (target({u"ManagerName",u"WatchPanel"})!=Target::MenuName ||
        target({u"ManagerName"})!=Target::Other) return 21;

    for (int limit:{0,1,37,-1,std::numeric_limits<int>::max()})
        for (bool culled:{false,true}) if (!round_trip({limit,culled})) return 7;

    // Two live components can have different owners for each field.
    Visibility menu,card;
    menu.update({12,false},true);
    card.update({8,true},true);
    if (!same(menu.update({21,true},false),{21,false}) || menu.owned() || !card.owned()) return 8;
    if (!same(card.update({0,false},false),{8,false}) || card.owned()) return 9;

    // The game changes both fields while the switch is still on.
    menu.update({0,true},true);
    auto hidden=menu.update({31,false},true);
    if (!same(hidden,{0,true}) || !menu.owned()) return 10;
    hidden=menu.update({9,true},true);
    if (!same(menu.update(hidden,false),{9,false}) || menu.owned()) return 11;
    menu.update({11,false},true);
    if (!same(menu.update({5,false},false),{5,false}) || menu.owned()) return 12;
}
