#include "lod_lock.h"
#include "uid/unity.h"
#include <MinHook.h>
#include <windows.h>
#include <array>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <ostream>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace ef::lod {
namespace {
using Object=void *;
using Weak=std::uint32_t;
// Il2CppTypeEnum values of the signatures accepted below.
enum Type : int { Void=1, Boolean=2, Int32=8, Float=12, ValueType=17, Class=18 };
enum class State { Idle, Pending, Connecting, Unavailable, Conflict, Ready };
constexpr const char *labels[]={"off","waiting for Unity","starting","unavailable","left to another plugin","active"};
// Multiplies the camera distance the game uses for the LOD of an art tag.
constexpr float nearBias=1e-7f;
// Art tags of animated characters, creatures and what they carry.
constexpr const char *tagNames[]={"Character","Actor","Enemy","NPC","Weapon","Animal","Cloth","SceneSkinAnimated","ShadowProxy"};

using Void0=void (*)(Object,const void *);
using Bool0=bool (*)(Object,const void *);
using SetLod=void (*)(Object,int32_t,const void *);
using Sync=void (*)(Object,Object,const void *);
using TagBias=void (*)(int32_t,float,const void *);

struct Fields {
    Object (*class_get_fields)(Object,Object *){};
    const char *(*field_get_name)(Object){};
    Object (*field_get_type)(Object){};
    void (*field_static_get_value)(Object,void *){};
    Object (*class_get_field_from_name)(Object,const char *){};
    size_t (*field_get_offset)(Object){};
    bool bind(HMODULE module) {
#define RESOLVE(name) name=reinterpret_cast<decltype(name)>(GetProcAddress(module,"il2cpp_" #name)); if (!name) return false
        RESOLVE(class_get_fields);
        RESOLVE(field_get_name);
        RESOLVE(field_get_type);
        RESOLVE(field_static_get_value);
        RESOLVE(class_get_field_from_name);
        RESOLVE(field_get_offset);
#undef RESOLVE
        return true;
    }
};

// Weak handles of live objects, so a switch at F10 reaches models that
// were loaded before it. Main thread only.
struct Ring {
    std::array<Weak,256> handles{};
    std::array<Object,256> seen{};
    size_t cursor{};
};

struct Lock {
    uid::UnityApi api;
    Fields fields;
    std::atomic<State> state{State::Idle};
    std::atomic<bool> wanted{};
    std::atomic<unsigned> revision{};
    std::atomic<DWORD> mainThread{};
    // Method infos, passed back to the methods they describe.
    struct {
        Object modelLoaded{},modelSet{},partRecover{},partSet{},npcSetup{},npcSync{},npcSet{},crowdSet{};
        Object check{},registerBias{},bias{},groupForce{},cloth{},face{},culled{},loaded{};
    } m;
    // Originals, each stored before its hook is enabled.
    Void0 modelLoaded{},partRecover{},npcSetup{},registerBias{};
    SetLod modelSet{},partSet{},npcSet{},crowdSet{},groupForce{};
    Sync npcSync{};
    Bool0 check{},cloth{},face{},culled{},loaded{};
    TagBias bias{};
    std::array<int32_t,16> tags{};
    size_t tagCount{};
    std::string tagNote,biasNote;
    size_t cachedPtr=SIZE_MAX;
    std::atomic<unsigned> hooks{};
    // Main thread only.
    unsigned applied{};
    bool everOn{},refreshing{};
    Object pipeline{};
    Ring models,parts,npcs;
    std::atomic<uint64_t> pinned{},refreshed{},kept{},failures{};
    // Render thread only.
    State reported=State::Idle;
    unsigned reportedHooks{};
    uint64_t reportedPinned{},reportedRefreshed{},reportedFailures{};
    unsigned attempts{};
    uint64_t nextAttempt{};
};
// The loader pins the runtime for the process lifetime: never destroyed.
Lock &lod() {static auto *s=new Lock;return *s;}

bool on_main(const Lock &s) {return s.mainThread.load(std::memory_order_relaxed)==GetCurrentThreadId();}
bool on(const Lock &s) {return s.wanted.load(std::memory_order_relaxed);}

// Calls into managed code that this module starts itself. A managed
// exception must not unwind into the game's caller of the hook.
template<class F,class... A> void invoke(Lock &s,F f,A... args) {
    if (!f) return;
    try {f(args...);} catch (...) {s.failures.fetch_add(1,std::memory_order_relaxed);}
}

bool alive(const Lock &s,Object o) {
    if (!o || s.cachedPtr==SIZE_MAX) return false;
    Object native{};
    std::memcpy(&native,static_cast<char *>(o)+s.cachedPtr,sizeof(native));
    return native!=nullptr;
}

void track(Lock &s,Ring &ring,Object o) {
    if (!o || s.refreshing) return;
    constexpr size_t none=SIZE_MAX;
    for (size_t i=0;i<ring.seen.size();++i)
        if (ring.seen[i]==o && ring.handles[i] && s.api.gchandle_get_target(ring.handles[i])==o) return;
    size_t slot=none;
    for (size_t i=0;i<ring.handles.size() && slot==none;++i) {
        if (ring.handles[i] && !s.api.gchandle_get_target(ring.handles[i])) {
            s.api.gchandle_free(ring.handles[i]);
            ring.handles[i]=0;
        }
        if (!ring.handles[i]) slot=i;
    }
    if (slot==none) {
        slot=ring.cursor++%ring.handles.size();
        s.api.gchandle_free(ring.handles[slot]);
    }
    ring.handles[slot]=s.api.gchandle_new_weakref(o,false);
    ring.seen[slot]=o;
}

void refresh(Lock &s,Ring &ring,SetLod set,Object method,int32_t lod) {
    for (size_t i=0;i<ring.handles.size();++i) {
        auto &h=ring.handles[i];
        if (!h) continue;
        const auto o=s.api.gchandle_get_target(h);
        if (!o) {s.api.gchandle_free(h);h=0;ring.seen[i]=nullptr;continue;}
        invoke(s,set,o,lod,static_cast<const void *>(method));
        s.refreshed.fetch_add(1,std::memory_order_relaxed);
    }
}

void near_bias(Lock &s) {
    for (size_t i=0;i<s.tagCount;++i) invoke(s,s.bias,s.tags[i],nearBias,static_cast<const void *>(s.m.bias));
}

// Applies a switch from F10 on the main thread, and the character bias
// again whenever the game builds a new render pipeline.
void sync(Lock &s,Object pipeline) {
    const auto revision=s.revision.load(std::memory_order_acquire);
    const bool rebuilt=pipeline && pipeline!=s.pipeline;
    if (pipeline) s.pipeline=pipeline;
    if (revision==s.applied && !(rebuilt && on(s))) return;
    s.applied=revision;
    const bool lock=on(s);
    if (!lock && !s.everOn) return;
    s.everOn|=lock;
    s.refreshing=true;
    if (lock) near_bias(s);
    else if (s.pipeline) invoke(s,s.registerBias,s.pipeline,static_cast<const void *>(s.m.registerBias));
    const int32_t lod=lock?0:-1;
    refresh(s,s.models,s.modelSet,s.m.modelSet,lod);
    refresh(s,s.parts,s.partSet,s.m.partSet,lod);
    refresh(s,s.npcs,s.npcSet,s.m.npcSet,lod);
    s.refreshing=false;
}

// Hooks. A forced LOD that the game asks for becomes LOD0, and models
// that finish loading are forced to LOD0 at once.
void model_set(Object self,int32_t index,const void *method) {
    auto &s=lod();
    if (on_main(s)) track(s,s.models,self);
    if (on(s)) index=0;
    s.modelSet(self,index,method);
}
void part_set(Object self,int32_t index,const void *method) {
    auto &s=lod();
    if (on_main(s)) track(s,s.parts,self);
    if (on(s)) index=0;
    s.partSet(self,index,method);
}
void npc_set(Object self,int32_t index,const void *method) {
    auto &s=lod();
    if (on_main(s)) track(s,s.npcs,self);
    if (on(s)) index=0;
    s.npcSet(self,index,method);
}
void crowd_set(Object self,int32_t index,const void *method) {
    auto &s=lod();
    if (on(s)) index=0;
    s.crowdSet(self,index,method);
}
void model_loaded(Object self,const void *method) {
    auto &s=lod();
    s.modelLoaded(self,method);
    if (!self || !on_main(s)) return;
    track(s,s.models,self);
    if (!on(s) || !s.modelSet) return;
    invoke(s,s.modelSet,self,0,static_cast<const void *>(s.m.modelSet));
    s.pinned.fetch_add(1,std::memory_order_relaxed);
}
void part_recover(Object self,const void *method) {
    auto &s=lod();
    s.partRecover(self,method);
    if (!self || !on_main(s)) return;
    track(s,s.parts,self);
    if (on(s)) invoke(s,s.partSet,self,0,static_cast<const void *>(s.m.partSet));
}
void npc_setup(Object self,const void *method) {
    auto &s=lod();
    s.npcSetup(self,method);
    if (!self || !on_main(s)) return;
    track(s,s.npcs,self);
    if (!on(s) || !s.npcSet) return;
    invoke(s,s.npcSet,self,0,static_cast<const void *>(s.m.npcSet));
    s.pinned.fetch_add(1,std::memory_order_relaxed);
}
void npc_sync(Object self,Object group,const void *method) {
    auto &s=lod();
    s.npcSync(self,group,method);
    if (!self || !on_main(s)) return;
    track(s,s.npcs,self);
    if (!on(s)) return;
    if (alive(s,group)) invoke(s,s.groupForce,group,0,static_cast<const void *>(s.m.groupForce));
    invoke(s,s.npcSet,self,0,static_cast<const void *>(s.m.npcSet));
}
bool check_setting(Object self,const void *method) {
    auto &s=lod();
    const bool result=s.check(self,method);
    if (on_main(s) && !s.refreshing) sync(s,self);
    return result;
}
void register_bias(Object self,const void *method) {
    auto &s=lod();
    s.registerBias(self,method);
    if (!on_main(s) || s.refreshing || !on(s)) return;
    if (self) s.pipeline=self;
    s.refreshing=true;
    near_bias(s);
    s.refreshing=false;
}
// Far crowd NPCs keep their cloth and faces moving while they are visible.
bool keep_moving(Lock &s,Object self) {
    if (!self || !on(s) || !on_main(s) || !s.culled || !s.loaded) return false;
    try {
        if (s.culled(self,s.m.culled) || !s.loaded(self,s.m.loaded)) return false;
    } catch (...) {s.failures.fetch_add(1,std::memory_order_relaxed);return false;}
    s.kept.fetch_add(1,std::memory_order_relaxed);
    return true;
}
bool can_cloth(Object self,const void *method) {
    auto &s=lod();
    return s.cloth(self,method) || keep_moving(s,self);
}
bool can_face(Object self,const void *method) {
    auto &s=lod();
    return s.face(self,method) || keep_moving(s,self);
}

// Accepted types of one parameter: an int may also be an enum.
struct Param {int type,other=-1;};
constexpr Param integer{Int32,ValueType};
// Any integer type up to eight bytes, or an enum.
constexpr Param anyInteger{-2};

bool accepts(const Param &p,int type) {
    if (p.type==anyInteger.type) return (type>=4 && type<=11) || type==ValueType;
    return type==p.type || type==p.other;
}

Object find(const uid::UnityApi &api,Object klass,const char *name,int result,std::initializer_list<Param> params,
            bool isStatic=false) {
    for (;klass;klass=api.class_get_parent(klass)) {
        Object iter{};
        while (auto method=api.class_get_methods(klass,&iter)) {
            if (std::strcmp(api.method_get_name(method),name) || api.method_get_param_count(method)!=params.size())
                continue;
            uint32_t implFlags{};
            if (bool(api.method_get_flags(method,&implFlags)&0x10)!=isStatic) continue;
            if (api.type_get_type(api.method_get_return_type(method))!=result) continue;
            uint32_t i=0;
            bool same=true;
            for (const auto &p:params) same=same && accepts(p,api.type_get_type(api.method_get_param(method,i++)));
            if (same) return method;
        }
    }
    return nullptr;
}

// Every method of this name as "[static ]return(params)" in Il2CppTypeEnum
// values, for the report when none has the expected signature.
std::string signatures(const uid::UnityApi &api,Object klass,const char *name) {
    std::string out;
    for (;klass;klass=api.class_get_parent(klass)) {
        Object iter{};
        while (auto method=api.class_get_methods(klass,&iter)) {
            if (std::strcmp(api.method_get_name(method),name)) continue;
            uint32_t implFlags{};
            if (!out.empty()) out+=';';
            if (api.method_get_flags(method,&implFlags)&0x10) out+="static ";
            out+=std::to_string(api.type_get_type(api.method_get_return_type(method)))+'(';
            const auto count=api.method_get_param_count(method);
            for (uint32_t i=0;i<count;++i)
                out+=(i?",":"")+std::to_string(api.type_get_type(api.method_get_param(method,i)));
            out+=')';
        }
    }
    return out.empty()?"no method":out;
}

bool discover(Lock &s,Object domain) {
    auto &api=s.api;
    size_t count{};
    auto assemblies=api.domain_get_assemblies(domain,&count);
    if (!assemblies || !count) return false;
    auto type=[&](const char *ns,const char *name)->Object {
        for (size_t i=0;i<count;++i)
            if (auto image=api.assembly_get_image(assemblies[i]))
                if (auto klass=api.class_from_name(image,ns,name)) return klass;
        return nullptr;
    };
    auto &m=s.m;
    const auto model=type("Beyond.Gameplay.View","BaseModelComponent");
    const auto part=type("Beyond.Gameplay.View","BaseModelViewPart");
    const auto npc=type("Beyond.NPC.Avatar","NPCAvatar");
    const auto crowd=type("Beyond.NPC","NPCCrowdEntityComponent");
    const auto crowdLod=type("Beyond.NPC.Lod","NPCCrowdLOD");
    const auto pipeline=type("HG.Rendering.Runtime","HGRenderPipeline");
    const auto culling=type("UnityEngine.HyperGryph","HGCullingSystem");
    const auto tags=type("HG.Rendering.Runtime","ArtTags");
    const auto group=type("UnityEngine","LODGroup");
    const auto object=type("UnityEngine","Object");
    if (model) {
        m.modelLoaded=find(api,model,"OnModelLoaded",Void,{});
        m.modelSet=find(api,model,"ForceSetLod",Void,{integer});
    }
    if (part) {
        m.partRecover=find(api,part,"_RecoverRenderVisibility",Void,{});
        m.partSet=find(api,part,"ForceSetLod",Void,{integer});
    }
    if (npc) {
        m.npcSetup=find(api,npc,"SetUpLodConfig",Void,{});
        m.npcSync=find(api,npc,"SyncLodSetting",Void,{{Class}});
        m.npcSet=find(api,npc,"ForceSetLod",Void,{integer});
    }
    if (crowd) m.crowdSet=find(api,crowd,"ForceSetLod",Void,{integer});
    if (crowdLod) {
        m.cloth=find(api,crowdLod,"CanUpdateBeyondCloth",Boolean,{});
        m.face=find(api,crowdLod,"CanUpdateFace",Boolean,{});
        m.culled=find(api,crowdLod,"get_isCulled",Boolean,{});
        m.loaded=find(api,crowdLod,"get_isLoadedModel",Boolean,{});
    }
    if (pipeline) {
        m.check=find(api,pipeline,"CheckGloablSetting",Boolean,{});
        m.registerBias=find(api,pipeline,"RegisterArtTagLODBias",Void,{});
    }
    s.biasNote.clear();
    if (!culling) s.biasNote="no HGCullingSystem";
    else {
        m.bias=find(api,culling,"SetArtTagLODBias",Void,{anyInteger,{Float}},true);
        if (!m.bias) s.biasNote=signatures(api,culling,"SetArtTagLODBias");
    }
    if (group) m.groupForce=find(api,group,"ForceLOD",Void,{integer});
    if (object)
        if (auto field=s.fields.class_get_field_from_name(object,"m_CachedPtr")) s.cachedPtr=s.fields.field_get_offset(field);
    s.tagCount=0;
    s.tagNote.clear();
    if (!tags) s.tagNote="no ArtTags";
    else {
        // ArtTags is an enum: its members are static literal fields of the
        // enum type itself, so accept the enum and every integer type up to
        // eight bytes, read into a zeroed 64-bit buffer.
        Object iter{};
        while (auto field=s.fields.class_get_fields(tags,&iter)) {
            const auto name=s.fields.field_get_name(field);
            if (!name) continue;
            for (const auto *wanted:tagNames) {
                if (std::strcmp(name,wanted)) continue;
                const int kind=api.type_get_type(s.fields.field_get_type(field));
                s.tagNote+=std::string(s.tagNote.empty()?"":",")+name+':';
                if (!((kind>=4 && kind<=11) || kind==ValueType)) {s.tagNote+="type"+std::to_string(kind);continue;}
                uint64_t value{};
                s.fields.field_static_get_value(field,&value);
                s.tagNote+=std::to_string(value);
                if (value<128 && s.tagCount<s.tags.size()) s.tags[s.tagCount++]=int32_t(value);
            }
        }
        if (s.tagNote.empty()) s.tagNote="no tag names";
    }
    return m.modelSet || m.partSet || m.npcSet || (m.bias && s.tagCount);
}

// IL2CPP MethodInfo starts with the generated method entry.
void *entry(Object method,HMODULE game) {
    if (!method) return nullptr;
    void *address{};
    std::memcpy(&address,method,sizeof(address));
    HMODULE owner{};
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,static_cast<LPCWSTR>(address),&owner) || owner!=game)
        return nullptr;
    return address;
}

DWORD game_thread() {
    struct Search {DWORD process,thread;} search{GetCurrentProcessId(),0};
    EnumWindows([](HWND window,LPARAM param)->BOOL {
        auto &found=*reinterpret_cast<Search *>(param);
        DWORD process{};
        const auto thread=GetWindowThreadProcessId(window,&process);
        wchar_t name[32]{};
        if (process!=found.process || !IsWindowVisible(window) || !GetClassNameW(window,name,32) ||
            std::wcscmp(name,L"UnityWndClass")) return TRUE;
        found.thread=thread;
        return FALSE;
    },reinterpret_cast<LPARAM>(&search));
    return search.thread;
}

unsigned install(Lock &s,HMODULE game) {
    // Identical method bodies may share one entry: hook it once, and give
    // every method that shares it the same original.
    std::vector<std::pair<void *,void *>> created;
    std::vector<void *> enable;
    auto hook=[&](Object method,auto detour,auto &original) {
        auto target=entry(method,game);
        if (!target) return;
        for (const auto &[address,next]:created)
            if (address==target) {original=reinterpret_cast<std::remove_reference_t<decltype(original)>>(next);return;}
        void *next{};
        if (MH_CreateHook(target,reinterpret_cast<void *>(detour),&next)!=MH_OK) return;
        original=reinterpret_cast<std::remove_reference_t<decltype(original)>>(next);
        created.emplace_back(target,next);
        enable.push_back(target);
    };
    auto &m=s.m;
    hook(m.modelSet,&model_set,s.modelSet);
    hook(m.partSet,&part_set,s.partSet);
    hook(m.npcSet,&npc_set,s.npcSet);
    hook(m.crowdSet,&crowd_set,s.crowdSet);
    if (s.modelSet) hook(m.modelLoaded,&model_loaded,s.modelLoaded);
    if (s.partSet) hook(m.partRecover,&part_recover,s.partRecover);
    if (s.npcSet) {
        hook(m.npcSetup,&npc_setup,s.npcSetup);
        hook(m.npcSync,&npc_sync,s.npcSync);
    }
    if (m.bias && s.tagCount) {
        s.bias=reinterpret_cast<TagBias>(entry(m.bias,game));
        if (!s.bias) s.biasNote="entry outside GameAssembly";
        hook(m.registerBias,&register_bias,s.registerBias);
    }
    s.groupForce=reinterpret_cast<SetLod>(entry(m.groupForce,game));
    s.culled=reinterpret_cast<Bool0>(entry(m.culled,game));
    s.loaded=reinterpret_cast<Bool0>(entry(m.loaded,game));
    if (s.culled && s.loaded) {
        hook(m.cloth,&can_cloth,s.cloth);
        hook(m.face,&can_face,s.face);
    }
    // The per-frame entry that applies switches comes last.
    hook(m.check,&check_setting,s.check);
    unsigned enabled=0;
    for (auto target:enable) enabled+=MH_EnableHook(target)==MH_OK;
    return enabled;
}

State connect(Lock &s) {
    if (GetModuleHandleW(L"hide_uid.dll") || GetModuleHandleW(L"EFMI-ForceLOD0.dll")) return State::Conflict;
    const auto game=GetModuleHandleW(L"GameAssembly.dll");
    if (!game) return State::Pending;
    if (!s.api.bind(game) || !s.fields.bind(game)) return State::Unavailable;
    const auto domain=s.api.domain_get();
    if (!domain) return State::Pending;
    const auto thread=s.api.thread_attach(domain);
    if (!thread) return State::Unavailable;
    const bool found=discover(s,domain);
    s.api.thread_detach(thread);
    if (!found) return State::Unavailable;
    const auto main=game_thread();
    if (!main) return State::Pending;
    s.mainThread.store(main);
    s.hooks.store(install(s,game));
    // Without the per-frame entry an F10 switch waits for newly loaded models.
    return s.hooks.load()?State::Ready:State::Unavailable;
}
}

void configure(bool enabled,std::ostream &log) {
    auto &s=lod();
    if (s.wanted.exchange(enabled)!=enabled) {
        s.revision.fetch_add(1,std::memory_order_release);
        log<<"LOD0 lock "<<(enabled?"requested":"released")<<'\n';
    }
    const auto state=s.state.load();
    if (enabled && (state==State::Idle || state==State::Unavailable || state==State::Conflict)) {
        s.attempts=0;
        s.nextAttempt=0;
        s.state.store(State::Pending);
    } else if (!enabled && state==State::Pending) s.state.store(State::Idle);
}

void on_frame() {
    auto &s=lod();
    if (s.state.load()!=State::Pending || !on(s)) return;
    // The device and the first frames can predate the managed game code.
    // Leave the launch handshake a few seconds, then retry with backoff.
    const auto now=GetTickCount64();
    if (!s.nextAttempt) {s.nextAttempt=now+3000;return;}
    if (now<s.nextAttempt) return;
    if (s.attempts==6) {s.state.store(State::Unavailable);return;}
    s.nextAttempt=now+(1000ull<<s.attempts++);
    s.state.store(State::Connecting);
    try {
        std::thread([&s] {
            try {s.state.store(connect(s));}
            catch (...) {s.state.store(State::Unavailable);}
        }).detach();
    } catch (...) {s.state.store(State::Unavailable);}
}

void report(std::ostream &log) {
    auto &s=lod();
    const auto state=s.state.load();
    const auto hooks=s.hooks.load();
    const auto pinned=s.pinned.load(),refreshed=s.refreshed.load(),failures=s.failures.load();
    if (state==s.reported && hooks==s.reportedHooks && pinned==s.reportedPinned &&
        refreshed==s.reportedRefreshed && failures==s.reportedFailures) return;
    s.reported=state;s.reportedHooks=hooks;
    s.reportedPinned=pinned;s.reportedRefreshed=refreshed;s.reportedFailures=failures;
    log<<"LOD0 lock "<<labels[unsigned(state)]<<(on(s)?"":" (switched off)")<<" hooks="<<hooks;
    // Written by the connecting thread before it publishes the state.
    if (state==State::Ready || state==State::Unavailable)
    {
        log<<" tags="<<s.tagCount<<" ("<<s.tagNote<<") distanceBias="<<bool(s.bias);
        if (!s.bias && !s.biasNote.empty()) log<<" ("<<s.biasNote<<')';
        log<<" frameEntry="<<bool(s.check);
    }
    log<<" pinned="<<pinned<<" refreshed="<<refreshed<<" keptMoving="<<s.kept.load()<<" failures="<<failures<<std::endl;
}
}
