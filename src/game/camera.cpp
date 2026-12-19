#include "camera.h"
#include "camera_settings.h"
#include "il2cpp.h"
#include "script/scripts.h"
#include <MinHook.h>
#include <windows.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <type_traits>

namespace ef::camera {
namespace {
using il2cpp::Object;
using il2cpp::Weak;
using il2cpp::Param;
enum class State { Idle, Pending, Connecting, Unavailable, Ready };
constexpr const char *labels[]={"off","waiting for Unity","starting","unavailable","active"};

// Generated entries. Vector3 and Quaternion by value follow Win64 rules
// for the same structs: passed and returned through hidden pointers.
using GetObject=Object (*)(Object,const void *);
using GetPose=void (*)(Object,Vec3 *,Quat *,const void *);
using SetPose=void (*)(Object,Vec3,Quat,const void *);
using GetVec=Vec3 (*)(Object,const void *);
using SetVec=void (*)(Object,Vec3,const void *);
using GetQuat=Quat (*)(Object,const void *);
using SetQuat=void (*)(Object,Quat,const void *);
using GetFloat=float (*)(Object,const void *);
using SetFloat=void (*)(Object,float,const void *);
using Tick=void (*)(Object,float,const void *);
using Push=void (*)(Object,void *,const void *);

struct Cam {
    uid::UnityApi api;
    il2cpp::Fields fields;
    std::atomic<State> state{State::Idle};
    std::atomic<bool> wanted{};
    std::atomic<DWORD> mainThread{};
    // Method infos, passed back to the methods they describe.
    struct {
        Object transform{},getPose{},setPose{},getPos{},setPos{},getRot{},setRot{};
        Object getFov{},setFov{},mainCamera{},tick{},push{};
    } m;
    GetObject transform{},mainCamera{};
    GetPose getPose{};
    SetPose setPose{};
    GetVec getPos{};
    SetVec setPos{};
    GetQuat getRot{};
    SetQuat setRot{};
    GetFloat getFov{};
    SetFloat setFov{};
    // Originals, each stored before its hook is enabled.
    Tick tick{};
    Push push{};
    size_t cachedPtr=SIZE_MAX,outputCamera=SIZE_MAX;
    // Written by the connecting thread before it publishes the state.
    std::string missing,note;
    std::atomic<unsigned> hooks{};
    // Published by the render thread under guard.
    std::mutex guard;
    Settings chosen,published;
    std::atomic<unsigned> revision{};
    // Main thread only.
    unsigned applied{};
    Settings active;
    Rig rig;
    Overlay overlay;
    Weak camera{};
    Object cameraSeen{};
    int64_t lastTick{},frequency{};
    bool busy{};
    std::atomic<bool> on{},locked{};
    std::atomic<uint64_t> overlays{},failures{};
    // Render thread only.
    State reported=State::Idle;
    unsigned reportedHooks{};
    bool reportedOn{},reportedLocked{};
    uint64_t reportedFailures{};
    unsigned attempts{};
    uint64_t nextAttempt{};
};
// The loader pins the runtime for the process lifetime: never destroyed.
Cam &cam() {static auto *s=new Cam;return *s;}

bool on_main(const Cam &s) {return s.mainThread.load(std::memory_order_relaxed)==GetCurrentThreadId();}

bool alive(const Cam &s,Object o) {
    if (!o) return false;
    Object native{};
    std::memcpy(&native,static_cast<char *>(o)+s.cachedPtr,sizeof(native));
    return native!=nullptr;
}

void read(const Cam &s,Object camera,Object transform,Pose &p) {
    if (s.getPose) s.getPose(transform,&p.position,&p.rotation,s.m.getPose);
    else {
        p.position=s.getPos(transform,s.m.getPos);
        p.rotation=s.getRot(transform,s.m.getRot);
    }
    p.fov=s.getFov(camera,s.m.getFov);
}

void write(const Cam &s,Object camera,Object transform,const Pose &target,const Pose &current) {
    if (!same_position(target.position,current.position) || !same_rotation(target.rotation,current.rotation)) {
        if (s.setPose) s.setPose(transform,target.position,target.rotation,s.m.setPose);
        else {
            s.setPos(transform,target.position,s.m.setPos);
            s.setRot(transform,target.rotation,s.m.setRot);
        }
    }
    if (!same_fov(target.fov,current.fov)) s.setFov(camera,target.fov,s.m.setFov);
}

void overlay(Cam &s,Object camera) {
    const auto transform=s.transform(camera,s.m.transform);
    if (!transform) return;
    Pose current,target;
    read(s,camera,transform,current);
    if (!s.overlay.update(current,s.rig,target)) return;
    write(s,camera,transform,target,current);
    s.overlays.fetch_add(1,std::memory_order_relaxed);
}

void hand_back(Cam &s,Object camera) {
    const auto transform=camera?s.transform(camera,s.m.transform):nullptr;
    if (!transform) {s.overlay.valid=false;return;}
    Pose current,target;
    read(s,camera,transform,current);
    if (s.overlay.restore(current,target)) write(s,camera,transform,target,current);
}

// The main camera of the manager. A new camera starts from its own pose.
Object main_camera(Cam &s,Object manager) {
    const auto camera=s.mainCamera(manager,s.m.mainCamera);
    if (camera!=s.cameraSeen || (s.camera && !s.api.gchandle_get_target(s.camera))) {
        if (s.camera) s.api.gchandle_free(s.camera);
        s.camera=camera?s.api.gchandle_new_weakref(camera,false):0;
        s.cameraSeen=camera;
        s.overlay.valid=false;
    }
    return alive(s,camera)?camera:nullptr;
}

unsigned sample(const Cam &s) {
    DWORD owner{};
    if (auto window=GetForegroundWindow()) GetWindowThreadProcessId(window,&owner);
    if (owner!=GetCurrentProcessId()) return 0;
    unsigned pressed{};
    for (unsigned a=0;a<ActionCount;++a) {
        const int key=s.active.keys[a];
        if (key && (a==Toggle || s.rig.on) && (GetAsyncKeyState(key)&0x8000)) pressed|=1u<<a;
    }
    return pressed;
}

float elapsed(Cam &s) {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const float dt=s.lastTick?float(double(now.QuadPart-s.lastTick)/double(s.frequency)):0.f;
    s.lastTick=now.QuadPart;
    return dt;
}

void frame(Cam &s,Object manager) {
    const auto revision=s.revision.load(std::memory_order_acquire);
    if (revision!=s.applied) {
        std::lock_guard lock(s.guard);
        s.active=s.published;
        s.applied=revision;
    }
    const bool wanted=s.wanted.load(std::memory_order_relaxed);
    if (!wanted && !s.rig.on) return;
    const auto camera=main_camera(s,manager);
    const float dt=elapsed(s);
    const auto events=wanted?s.rig.step(sample(s),dt,s.active.speeds,s.overlay.valid?&s.overlay.base:nullptr):
        s.rig.stop();
    if (events&TurnedOff) hand_back(s,camera);
    else if (s.rig.on && camera) overlay(s,camera);
    s.on.store(s.rig.on,std::memory_order_relaxed);
    s.locked.store(s.rig.locked,std::memory_order_relaxed);
}

// Hooks. Both run after the original, so the offset lands on what the
// game wrote last in either order.
void tail_late_tick(Object self,float dt,const void *method) {
    auto &s=cam();
    s.tick(self,dt,method);
    if (!self || !on_main(s) || s.busy) return;
    s.busy=true;
    // A managed exception must not unwind into the game's caller.
    try {frame(s,self);} catch (...) {s.failures.fetch_add(1,std::memory_order_relaxed);}
    s.busy=false;
}
void push_state(Object self,void *state,const void *method) {
    auto &s=cam();
    s.push(self,state,method);
    if (!self || !on_main(s) || s.busy || !s.rig.on || !s.camera) return;
    Object output{};
    std::memcpy(&output,static_cast<char *>(self)+s.outputCamera,sizeof(output));
    const auto camera=s.api.gchandle_get_target(s.camera);
    if (!camera || output!=camera || !alive(s,camera)) return;
    s.busy=true;
    try {overlay(s,camera);} catch (...) {s.failures.fetch_add(1,std::memory_order_relaxed);}
    s.busy=false;
}

bool discover(Cam &s,Object domain) {
    using namespace il2cpp;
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
    const auto component=type("UnityEngine","Component");
    const auto transform=type("UnityEngine","Transform");
    const auto camera=type("UnityEngine","Camera");
    const auto object=type("UnityEngine","Object");
    const auto manager=type("Beyond.Gameplay.View","CameraManager");
    const auto brain=type("Cinemachine","CinemachineBrain");
    s.missing.clear();
    s.note.clear();
    auto add=[](std::string &list,const std::string &item) {list+=(list.empty()?"":",")+item;};
    auto get=[&](Object klass,const char *name,int result,std::initializer_list<Param> params) {
        return klass?il2cpp::find(api,klass,name,result,params):nullptr;
    };
    auto need=[&](Object &slot,Object klass,const char *label,const char *name,int result,
                  std::initializer_list<Param> params) {
        slot=get(klass,name,result,params);
        if (!slot) add(s.missing,std::string(label)+'.'+name);
    };
    auto &m=s.m;
    need(m.transform,component,"Component","get_transform",Class,{});
    need(m.getFov,camera,"Camera","get_fieldOfView",Float,{});
    need(m.setFov,camera,"Camera","set_fieldOfView",Void,{{Float}});
    need(m.mainCamera,manager,"CameraManager","get_mainCamera",Class,{});
    need(m.tick,manager,"CameraManager","TailLateTick",Void,{{Float}});
    m.getPose=get(transform,"GetPositionAndRotation",Void,{{ValueType},{ValueType}});
    m.setPose=get(transform,"SetPositionAndRotation",Void,{{ValueType},{ValueType}});
    if (!m.getPose || !m.setPose) {
        m.getPose=m.setPose=nullptr;
        need(m.getPos,transform,"Transform","get_position",ValueType,{});
        need(m.setPos,transform,"Transform","set_position",Void,{{ValueType}});
        need(m.getRot,transform,"Transform","get_rotation",ValueType,{});
        need(m.setRot,transform,"Transform","set_rotation",Void,{{ValueType}});
        add(s.note,"separate position and rotation");
    }
    if (object)
        if (auto field=s.fields.class_get_field_from_name(object,"m_CachedPtr")) s.cachedPtr=s.fields.field_get_offset(field);
    if (s.cachedPtr==SIZE_MAX) add(s.missing,"Object.m_CachedPtr");
    // The brain hook is optional: TailLateTick alone still sees each frame.
    m.push=get(brain,"PushStateToUnityCamera",Void,{{ValueType}});
    if (brain)
        if (auto field=s.fields.class_get_field_from_name(brain,"m_OutputCamera")) s.outputCamera=s.fields.field_get_offset(field);
    if (!m.push || s.outputCamera==SIZE_MAX) {
        m.push=nullptr;
        add(s.note,brain?"no brain hook ("+signatures(api,brain,"PushStateToUnityCamera")+")":"no CinemachineBrain");
    }
    return s.missing.empty();
}

bool link(Cam &s,HMODULE game) {
    auto &m=s.m;
    auto call=[&](Object method,auto &fn,const char *name) {
        if (!method) return;
        fn=reinterpret_cast<std::remove_reference_t<decltype(fn)>>(il2cpp::entry(method,game));
        if (!fn) s.missing+=std::string(s.missing.empty()?"":",")+name+" entry";
    };
    call(m.transform,s.transform,"get_transform");
    call(m.mainCamera,s.mainCamera,"get_mainCamera");
    call(m.getPose,s.getPose,"GetPositionAndRotation");
    call(m.setPose,s.setPose,"SetPositionAndRotation");
    call(m.getPos,s.getPos,"get_position");
    call(m.setPos,s.setPos,"set_position");
    call(m.getRot,s.getRot,"get_rotation");
    call(m.setRot,s.setRot,"set_rotation");
    call(m.getFov,s.getFov,"get_fieldOfView");
    call(m.setFov,s.setFov,"set_fieldOfView");
    return s.missing.empty();
}

unsigned install(Cam &s,HMODULE game) {
    unsigned enabled=0;
    auto hook=[&](Object method,auto detour,auto &original,const char *name) {
        const auto target=il2cpp::entry(method,game);
        void *next{};
        if (!target || MH_CreateHook(target,reinterpret_cast<void *>(detour),&next)!=MH_OK) {
            s.missing+=std::string(s.missing.empty()?"":",")+name+" hook";
            return false;
        }
        original=reinterpret_cast<std::remove_reference_t<decltype(original)>>(next);
        if (MH_EnableHook(target)!=MH_OK) {
            MH_RemoveHook(target);
            original=nullptr;
            s.missing+=std::string(s.missing.empty()?"":",")+name+" hook";
            return false;
        }
        ++enabled;
        return true;
    };
    if (s.m.push) hook(s.m.push,&push_state,s.push,"PushStateToUnityCamera");
    // The per-frame entry that finds the camera and reads keys comes last.
    hook(s.m.tick,&tail_late_tick,s.tick,"TailLateTick");
    return enabled;
}

State connect(Cam &s) {
    const auto game=GetModuleHandleW(L"GameAssembly.dll");
    if (!game) return State::Pending;
    if (!s.api.bind(game) || !s.fields.bind(game)) {s.missing="il2cpp exports";return State::Unavailable;}
    const auto domain=s.api.domain_get();
    if (!domain) return State::Pending;
    const auto thread=s.api.thread_attach(domain);
    if (!thread) return State::Unavailable;
    const bool found=discover(s,domain);
    s.api.thread_detach(thread);
    if (!found || !link(s,game)) return State::Unavailable;
    const auto main=il2cpp::game_thread();
    if (!main) return State::Pending;
    s.mainThread.store(main);
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    s.frequency=frequency.QuadPart;
    s.hooks.store(install(s,game));
    return s.tick?State::Ready:State::Unavailable;
}
}

void configure(const std::filesystem::path &base,const Scripts &scripts,std::ostream &log) {
    auto &s=cam();
    auto next=read_settings(base,s.chosen);
    if (!next.valid) log<<"Camera settings unrecognised, keeping previous selection\n";
    s.chosen=next;
    if (next.present && next.keys[Toggle]) {
        if (scripts.uses_single_key(next.toggle)) {
            log<<"Free camera toggle conflict key="<<next.toggle<<'\n';
            next.keys[Toggle]=0;
        } else log<<"Free camera toggle key="<<next.toggle<<'\n';
    }
    {
        std::lock_guard lock(s.guard);
        s.published=next;
    }
    s.revision.fetch_add(1,std::memory_order_release);
    // Without a toggle the camera can never move: stay disconnected.
    const bool enabled=next.present && next.enabled && next.keys[Toggle];
    if (s.wanted.exchange(enabled)!=enabled) log<<"Free camera "<<(enabled?"requested":"released")<<'\n';
    const auto state=s.state.load();
    if (enabled && (state==State::Idle || state==State::Unavailable)) {
        s.attempts=0;
        s.nextAttempt=0;
        s.state.store(State::Pending);
    } else if (!enabled && state==State::Pending) s.state.store(State::Idle);
}

void on_frame() {
    auto &s=cam();
    if (s.state.load()!=State::Pending || !s.wanted.load()) return;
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
    auto &s=cam();
    const auto state=s.state.load();
    const auto hooks=s.hooks.load();
    const bool on=s.on.load(),locked=s.locked.load();
    const auto failures=s.failures.load();
    if (state==s.reported && hooks==s.reportedHooks && on==s.reportedOn && locked==s.reportedLocked &&
        failures==s.reportedFailures) return;
    s.reported=state;s.reportedHooks=hooks;s.reportedOn=on;s.reportedLocked=locked;s.reportedFailures=failures;
    log<<"Free camera "<<labels[unsigned(state)]<<(s.wanted.load()?"":" (switched off)")<<" hooks="<<hooks
       <<" on="<<on<<" mode="<<(locked?"locked":"relative")<<" overlays="<<s.overlays.load()<<" failures="<<failures;
    // Written by the connecting thread before it publishes the state.
    if (state==State::Unavailable && !s.missing.empty()) log<<" missing="<<s.missing;
    if ((state==State::Ready || state==State::Unavailable) && !s.note.empty()) log<<" ("<<s.note<<')';
    log<<std::endl;
}
}
