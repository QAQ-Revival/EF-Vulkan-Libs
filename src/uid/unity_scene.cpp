#include "unity.h"
#include <cstring>

namespace ef::uid {
Object UnityScene::call(Object method,Object instance,Object *args) {
    Object error{};
    auto result=api.runtime_invoke(method,instance,args,&error);
    return error?nullptr:result;
}
bool UnityScene::set(Object method,Object instance,Object value) {
    Object error{};
    api.runtime_invoke(method,instance,&value,&error);
    return !error;
}
bool UnityScene::flag(Object method,Object instance,bool &value,Object *args) {
    auto result=call(method,instance,args);
    auto data=result?api.object_unbox(result):nullptr;
    if (!data) return false;
    value=*static_cast<unsigned char *>(data)!=0;
    return true;
}

Object UnityScene::find(Target target) {
    if (!methods.find || !methods.component) return nullptr;
    auto label=[&](const char *path)->Object {
        Object key=api.string_new(path);
        auto go=key?call(methods.find,nullptr,&key):nullptr;
        if (!go) return nullptr;
        Object type=api.string_new("TextMeshProUGUI");
        return type?call(methods.component,go,&type):nullptr;
    };
    switch (target) {
    case Target::Watermark: return label("UINode/UIRoot/UIDPanelPanel/Main/TextNode/Text");
    case Target::Menu: return label("ManagerNumber");
    case Target::Card: return label("PlayerUidTxt");
    case Target::MenuName: case Target::CardName:
        for (auto key:{"ManagerName","NameText","NameTxt"}) {
            if (target==Target::CardName && !std::strcmp(key,"ManagerName")) continue;
            auto object=label(key);
            if (object && identify_object(object)==target) return object;
        }
        return nullptr;
    default: return nullptr;
    }
}

Target UnityScene::identify_object(Object object) {
    std::array<std::array<char16_t,48>,24> names;
    std::array<std::u16string_view,24> path;
    auto node=object;
    size_t n=0;
    while (node && n<names.size()) {
        auto name=call(methods.name,node);
        if (!name) return Target::Other;
        const auto len=api.string_length(name);
        if (len<=0 || size_t(len)>names[n].size()) return Target::Other;
        // Copy before the next managed call. Only node names ever leave Unity.
        std::memcpy(names[n].data(),api.string_chars(name),size_t(len)*sizeof(char16_t));
        path[n]={names[n].data(),size_t(len)};
        if (n==1 && path[0]==u"Text" && path[1]!=u"TextNode") return Target::Other;
        if (!n) {
            if (path[0]!=u"Text" && path[0]!=u"ManagerNumber" && path[0]!=u"PlayerUidTxt" &&
                !name_candidate(path[0])) return Target::Other;
            node=call(methods.transform,object);
            if (!node) return Target::Other;
        }
        ++n;
        Object error{};
        node=api.runtime_invoke(methods.parent,node,nullptr,&error);
        if (error) return Target::Other;
    }
    if (node) return Target::Other;
    return identify({path.data(),n});
}

Weak UnityScene::watch(Object object) {return api.gchandle_new_weakref(object,false);}
void UnityScene::release(Weak handle) {api.gchandle_free(handle);}
bool UnityScene::resolve(Weak handle,Object &result) {
    auto obj=api.gchandle_get_target(handle);
    bool alive{};
    if (obj && !flag(methods.alive,nullptr,alive,&obj)) return false;
    result=alive?obj:nullptr;
    return true;
}
bool UnityScene::active(Object object) {
    auto go=call(methods.gameObject,object);
    bool visible{};
    return go && flag(methods.active,go,visible) && visible;
}
bool UnityScene::read(Object object,Display &state) {
    auto boxed=call(methods.limit,object);
    auto data=boxed?api.object_unbox(boxed):nullptr;
    if (!data) return false;
    state.limit=*static_cast<int *>(data);
    auto renderer=call(methods.renderer,object);
    return renderer && flag(methods.cull,renderer,state.culled);
}
bool UnityScene::change(Object object,Display before,Display after) {
    if (before.limit!=after.limit && !set(methods.setLimit,object,&after.limit)) return false;
    if (before.culled!=after.culled) {
        auto renderer=call(methods.renderer,object);
        if (!renderer || !set(methods.setCull,renderer,&after.culled)) return false;
    }
    Display actual{};
    return read(object,actual) && after.limit==actual.limit && after.culled==actual.culled;
}
}
