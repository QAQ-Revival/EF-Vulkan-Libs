#include "service.h"
#include "unity.h"
#include <MinHook.h>
#include <atomic>
#include <cstring>
#include <ostream>
#include <thread>

namespace ef::uid {
namespace {
enum class State { Idle, Pending, Connecting, Unavailable, Conflict, Waiting, Ready };
constexpr const char *labels[]={"off","waiting for Unity","starting","unavailable","external controller","waiting for canvas","active"};
struct Ui {
    UnityScene scene;
    Controller controller;
    using Canvas=void (*)(Object);
    using Mesh=void (*)(Object,Object);
    Canvas canvas{};
    Mesh mesh{};
    std::atomic<State> state{State::Idle};
    std::atomic<unsigned> requested{};
    std::atomic<uint64_t> lease{};
    std::atomic<DWORD> mainThread{};
    // Only accessed on the UI thread.
    unsigned applied{};
    uint64_t nextFrame{};
    bool syncing{};
    // Only accessed by the render thread, under the existing runtime lock.
    State reported=State::Idle;
    unsigned lastMask{};
    unsigned attempts{};
    uint64_t nextAttempt{};
};
// The loader pins the runtime for the process lifetime. Avoid managed
// calls from static destructors after the Unity domain has shut down.
Ui &ui() {static auto *service=new Ui;return *service;}

void publish(Ui &s,uint64_t now) {
    const auto mask=s.controller.controlled();
    // Include the exact settings that produced the acknowledgement so
    // a reload cannot mistake an old "show" for a confirmed "hide".
    s.lease.store(mask?((now+1000)<<9)|(s.applied<<3)|mask:0,std::memory_order_release);
}

void tick(Ui &s) {
    const auto desired=s.requested.load(std::memory_order_acquire);
    if (!desired && !s.controller.tracking()) {s.applied=0;return;}
    auto now=GetTickCount64();
    if (s.applied==desired && now<s.nextFrame) return;
    s.nextFrame=now+125;
    s.applied=desired;
    s.controller.frame(s.scene,{desired&7,(desired>>3)&7},now);
    publish(s,now);
}

void canvas_event(Object info) {
    auto &s=ui();
    auto state=s.state.load(std::memory_order_acquire);
    if (state==State::Waiting) {
        DWORD process{};
        auto owner=GetWindowThreadProcessId(GetForegroundWindow(),&process);
        if (process==GetCurrentProcessId() && owner==GetCurrentThreadId()) {
            s.mainThread.store(owner);
            s.state.store(State::Ready);
            state=State::Ready;
        }
    }
    if (state==State::Ready && s.mainThread.load()==GetCurrentThreadId() && !s.syncing) {
        s.syncing=true;
        try {tick(s);} catch (...) {s.lease.store(0);}
        s.syncing=false;
    }
    s.canvas(info);
}

void generate_mesh(Object label,Object info) {
    auto &s=ui();
    if (s.mainThread.load()==GetCurrentThreadId() && !s.syncing && (s.requested.load() || s.applied)) {
        s.syncing=true;
        try {
            if (s.applied!=s.requested.load()) tick(s);
            s.controller.before_mesh(s.scene,label);
            publish(s,GetTickCount64());
        } catch (...) {s.lease.store(0);}
        s.syncing=false;
    }
    s.mesh(label,info);
}

// IL2CPP MethodInfo starts with the generated method entry. Only use
// resolved methods with the exact signatures checked by UnityScene.
Object entry(Object method,HMODULE expected) {
    Object address{};
    std::memcpy(&address,method,sizeof(address));
    HMODULE owner{};
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(address),&owner) ||
        owner!=expected) return nullptr;
    return address;
}

State connect(Ui &s) {
    if (GetModuleHandleW(L"hide_uid.dll") || GetModuleHandleW(L"applepie_manager.dll")) return State::Conflict;
    auto game=GetModuleHandleW(L"GameAssembly.dll");
    if (!game) return State::Pending;
    auto &api=s.scene.api;
    if (!api.bind(game)) return State::Unavailable;
    auto domain=api.domain_get();
    if (!domain) return State::Pending;
    auto thread=api.thread_attach(domain);
    if (!thread) return State::Unavailable;
    const auto ready=s.scene.discover(domain);
    api.thread_detach(thread);
    if (!ready) return State::Pending;
    auto canvas=entry(s.scene.methods.canvasEvent,game);
    auto mesh=entry(s.scene.methods.generateMesh,game);
    if (!canvas || !mesh || canvas==mesh) return State::Unavailable;
    if (MH_CreateHook(canvas,reinterpret_cast<Object>(canvas_event),reinterpret_cast<Object *>(&s.canvas))!=MH_OK)
        return State::Unavailable;
    if (MH_CreateHook(mesh,reinterpret_cast<Object>(generate_mesh),reinterpret_cast<Object *>(&s.mesh))!=MH_OK) {
        MH_RemoveHook(canvas);
        return State::Unavailable;
    }
    if (MH_EnableHook(mesh)==MH_OK && MH_EnableHook(canvas)==MH_OK) return State::Waiting;
    MH_RemoveHook(mesh);
    MH_RemoveHook(canvas);
    return State::Unavailable;
}
}

void configure(const std::filesystem::path &base,std::ostream &log) {
    auto settings=read_settings(base);
    if (!settings.valid) {log<<"UID settings unrecognised; previous selection retained\n";return;}
    auto &s=ui();
    const auto desired=settings.controlled|(settings.hidden<<3);
    if (s.requested.exchange(desired)!=desired) s.lease.store(0);
    const auto state=s.state.load();
    s.attempts=0;
    s.nextAttempt=0;
    if (state==State::Idle || state==State::Pending || state==State::Unavailable || state==State::Conflict) {
        s.state.store(desired?State::Pending:State::Idle);
    }
    if (desired) log<<"UID controls requested="<<settings.controlled<<" hidden="<<settings.hidden<<'\n';
}

void on_frame() {
    auto &s=ui();
    if (s.state.load()!=State::Pending || !s.requested.load()) return;
    // The Vulkan device can predate the managed UI assemblies. Retry from
    // foreground frames only, with no sleeping worker during device shutdown.
    const auto now=GetTickCount64();
    if (now<s.nextAttempt) return;
    if (s.attempts==6) {s.state.store(State::Unavailable);return;}
    s.nextAttempt=now+(500ull<<s.attempts++);
    s.state.store(State::Connecting);
    try {
        std::thread([&s] {
            try {s.state.store(connect(s));}
            catch (...) {s.state.store(State::Unavailable);}
        }).detach();
    } catch (...) {s.state.store(State::Unavailable);}
}

void suspend() {
    ui().requested.store(0);
    ui().lease.store(0);
}
Settings confirmed() noexcept {
    const auto &s=ui();
    const auto lease=s.lease.load(std::memory_order_acquire);
    const auto applied=unsigned(lease>>3)&63;
    if (!lease || GetTickCount64()>=(lease>>9) ||
        applied!=s.requested.load(std::memory_order_acquire)) return {};
    const auto mask=unsigned(lease)&7;
    return {mask,mask&(applied>>3)};
}
void report(std::ostream &log) {
    auto &s=ui();
    auto state=s.requested.load()?s.state.load():State::Idle;
    auto mask=confirmed().controlled;
    if (s.reported==state && s.lastMask==mask) return;
    s.reported=state;s.lastMask=mask;
    log<<"UID controls "<<labels[unsigned(state)]<<" confirmed="<<mask<<std::endl;
}
}
