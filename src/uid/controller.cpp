#include "controller.h"

namespace ef::uid {
void Controller::forget(Scene &scene,Tracked &item) {
    scene.release(item.handle);
    item={};
}

void Controller::sync(Scene &scene,Tracked &item,Object object,bool enabled) {
    const auto bit=unsigned(item.target);
    item.confirmed=false;
    Display before{};
    if (!scene.read(object,before)) {failed|=bit;return;}
    auto saved=item.visibility;
    const bool hide=enabled && settings.hides(item.target);
    auto after=saved.update(before,hide);
    const bool changed=after.limit!=before.limit || after.culled!=before.culled;
    if (changed) {
        if (!scene.change(object,before,after)) {
            // A setter could have succeeded before the other failed.
            if (hide) item.visibility=saved;
            failed|=bit;
            return;
        }
    }
    // Count only verified writes that restore both owned visibility fields.
    const bool restore=!hide && changed && item.visibility.restores_visible() &&
                       after.limit>0 && !after.culled;
    item.visibility=saved;
    if (enabled) item.confirmed=scene.active(object);
    if (item.confirmed && hide && after.limit==0 && after.culled) hidden|=bit;
    // On release to inherit, report the hand-back of the tracked instance
    // without turning it into a live confirmation or querying the page again.
    if (restore && (item.confirmed || !settings.manages(item.target))) restored|=bit;
    if (!enabled) forget(scene,item);
}

void Controller::observe(Scene &scene,Object object) {
    if (!object) return;
    Tracked *empty=nullptr;
    for (auto &item:tracked) {
        if (!item.handle) {if (!empty) empty=&item;continue;}
        if (!scene.matches(item.handle,object)) continue;
        const auto target=scene.identify_object(object);
        sync(scene,item,object,settings.manages(item.target) && target==item.target);
        return;
    }
    auto target=scene.identify_object(object);
    if (!settings.manages(target)) return;
    if (!empty || !(empty->handle=scene.watch(object))) {
        failed|=unsigned(target);
        return;
    }
    empty->target=target;
    sync(scene,*empty,object,true);
}

void Controller::before_mesh(Scene &scene,Object object) {
    hidden=restored=0;
    if (settings.controlled) observe(scene,object);
}

bool Controller::tracking() const {
    for (const auto &item:tracked) if (item.handle) return true;
    return false;
}

unsigned Controller::controlled() const {
    unsigned matched=0;
    for (const auto &item:tracked) if (item.confirmed) matched|=unsigned(item.target);
    return matched&~failed&settings.controlled;
}

Observation Controller::observation() const {
    const auto mask=controlled();
    return {mask,hidden&mask,restored&~failed};
}

void Controller::frame(Scene &scene,Settings next,std::uint64_t now) {
    const bool changed=next!=settings;
    settings=next;
    failed=hidden=restored=0;
    const bool search=changed || now>=nextSearch;
    for (auto &item:tracked) {
        if (!item.handle) continue;
        Object object{};
        if (!scene.resolve(item.handle,object)) {
            item.confirmed=false;
            failed|=unsigned(item.target);
            continue;
        }
        if (!object) {forget(scene,item);continue;}
        // A page may recycle a component for another purpose. Return
        // the old visibility before giving control back to the page.
        const bool keep=settings.manages(item.target) && scene.identify_object(object)==item.target;
        sync(scene,item,object,keep);
    }
    if (!search || !next.controlled) return;
    // Existing labels may already be on screen. New labels are observed
    // during mesh generation, before their first draw.
    nextSearch=now+2000;
    for (auto target:{Target::Watermark,Target::Menu,Target::Card,Target::MenuName,Target::CardName})
        if (settings.manages(target) && !((controlled()|failed)&unsigned(target))) observe(scene,scene.find(target));
}
}
