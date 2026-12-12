#include "visibility.h"
#include <algorithm>
#include <array>

namespace ef::uid {
Target identify(std::span<const std::u16string_view> leafToRoot) noexcept {
    if (leafToRoot.empty()) return Target::Other;
    const auto leaf=leafToRoot.front();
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
    // Never claim a label inside the latency indicator.
    if (std::find(leafToRoot.begin(),leafToRoot.end(),u"PingCon")!=leafToRoot.end()) return Target::Other;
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
