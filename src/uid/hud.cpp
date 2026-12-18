#include "hud.h"
#include "unity.h"
#include "script/scripts.h"
#include <ostream>

namespace ef::uid {
Object UnityScene::hud_group() {
    if (!methods.alpha || !methods.setAlpha || !methods.enabled || !methods.find || !methods.component) return nullptr;
    auto path=api.string_new("UINode/UIRoot");
    auto root=path?call(methods.find,nullptr,&path):nullptr;
    if (!root) return nullptr;
    auto type=api.string_new("CanvasGroup");
    auto group=type?call(methods.component,root,&type):nullptr;
    bool enabled{};
    if (!group || !flag(methods.enabled,group,enabled) || !enabled) return nullptr;
    return group;
}

bool UnityScene::group_opacity(Object group,float &alpha) {
    auto box=call(methods.alpha,group);
    auto data=box?api.object_unbox(box):nullptr;
    if (!data) return false;
    alpha=*static_cast<float *>(data);
    return alpha>=0 && alpha<=1;
}

bool UnityScene::set_opacity(Object group,float alpha) {
    float current{};
    return set(methods.setAlpha,group,&alpha) && group_opacity(group,current) && current==alpha;
}

void HudVisibility::forget(UnityScene &scene) {
    if (handle) scene.release(handle);
    handle=0;
    owned=false;
}

HudStatus HudVisibility::update(UnityScene &scene,bool held,std::uint64_t now) {
    Object group=nullptr;
    if (handle) {
        if (!scene.resolve(handle,group)) return HudStatus::Pending;
        if (!group) forget(scene);
    }
    if (held && !group) {
        if (now<checkAt) return HudStatus::Unavailable;
        checkAt=now+250;
        group=scene.hud_group();
        if (!group || !(handle=scene.watch(group))) return HudStatus::Unavailable;
    } else if (held && now>=checkAt) {
        checkAt=now+250;
        // A scene switch can leave the old root alive. Restore it first.
        if (scene.hud_group()!=group) held=false;
    }
    if (!group) {checkAt=0;return HudStatus::Idle;}
    float alpha{};
    if (!scene.group_opacity(group,alpha)) return HudStatus::Pending;
    if (held) {
        if (alpha>0) {
            saved=alpha;
            owned=true;
            if (!scene.set_opacity(group,0)) return HudStatus::Pending;
        }
        return owned?HudStatus::Hidden:HudStatus::Unavailable;
    }
    // A fade initiated by the scene on release takes precedence.
    const bool restore=owned && alpha==0;
    if (restore && !scene.set_opacity(group,saved)) return HudStatus::Pending;
    forget(scene);
    checkAt=0;
    return restore?HudStatus::Restored:HudStatus::Idle;
}

void HudShortcut::configure(const Scripts &scripts,std::ostream &log) {
    cancel();
    reported=HudStatus::Idle;
    status.store(HudStatus::Idle);
    const auto &options=scripts.options();
    if (!options.valid) log<<"Native options unrecognised, keeping previous selection\n";
    key=options.hudKey;
    if (!enabled()) return;
    if (scripts.uses_single_key(key)) {
        log<<"HUD shortcut conflict key="<<key<<'\n';
        key.clear();
    } else log<<"HUD shortcut hold key="<<key<<'\n';
}

void HudShortcut::sample(const Frame &input,std::uint64_t now) {
    if (!enabled()) return;
    if (!input.focused || !input.pressed) {cancel();return;}
    if (!input.pressed(key)) {blocked=false;until.store(0);return;}
    if (input.pressed("escape") || input.pressed("f10") || !input.pressed("no_modifiers")) cancel();
    if (!blocked) until.store(now+250);
}

void HudShortcut::canvas(UnityScene &scene,std::uint64_t now) {
    const bool held=now<until.load();
    if (held || visibility.tracking()) status.store(visibility.update(scene,held,now));
}

void HudShortcut::report(std::ostream &log,bool unavailable) {
    if (!enabled()) return;
    const auto current=unavailable?HudStatus::Unavailable:status.load();
    if (current==reported) return;
    reported=current;
    constexpr const char *values[]={"idle","hidden","unavailable","restored","pending"};
    log<<"HUD opacity "<<values[unsigned(current)]<<'\n';
}
} // namespace ef::uid
