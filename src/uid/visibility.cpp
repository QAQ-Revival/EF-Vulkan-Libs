#include "visibility.h"
#include <algorithm>
#include <array>

namespace ef::uid {
bool name_candidate(std::u16string_view name) noexcept {
    return name==u"ManagerName" || name==u"NameText" || name==u"NameTxt";
}

Target identify(std::span<const std::u16string_view> leafToRoot) noexcept {
    if (leafToRoot.empty()) return Target::Other;
    const auto leaf=leafToRoot.front();
    auto ancestor=[&](std::u16string_view name) {
        return std::find(leafToRoot.begin(),leafToRoot.end(),name)!=leafToRoot.end();
    };
    if (ancestor(u"PingCon")) return Target::Other;
    if (name_candidate(leaf)) {
        // A profile can be opened over the menu. Give the inner profile
        // ownership and leave unrelated labels with generic names alone.
        if (ancestor(u"PersonalInfoNode")) return leaf==u"ManagerName"?Target::Other:Target::CardName;
        return ancestor(u"WatchPanel")?Target::MenuName:Target::Other;
    }
    Target target;
    if (leaf==u"ManagerNumber") target=Target::Menu;
    else if (leaf==u"PlayerUidTxt") target=Target::Card;
    else {
        constexpr std::array<std::u16string_view,6> watermark{
            u"Text",u"TextNode",u"Main",u"UIDPanelPanel",u"UIRoot",u"UINode"
        };
        if (leafToRoot.size()<watermark.size() ||
            !std::equal(watermark.begin(),watermark.end(),leafToRoot.begin())) return Target::Other;
        target=Target::Watermark;
    }
    return target;
}

Display Visibility::update(Display current,bool hide) noexcept {
    if (hide) {
        // A game update during hiding becomes the new value to restore.
        // Seeing our own override again must leave the saved state intact.
        if (current.limit!=0) restoreLimit=current.limit;
        if (!current.culled) restoreCull=true;
        return {0,true};
    }
    if (restoreLimit!=0 && current.limit==0) current.limit=restoreLimit;
    if (restoreCull && current.culled) current.culled=false;
    restoreLimit=0;
    restoreCull=false;
    return current;
}

bool Visibility::owned() const noexcept {
    // A zero limit or an already culled renderer needed no change.
    return restoreLimit!=0 || restoreCull;
}
}
