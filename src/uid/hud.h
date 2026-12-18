#pragma once
#include "controller.h"
#include <atomic>
#include <string>

namespace ef {
class Scripts;
struct Frame;
namespace uid {
struct UnityScene;
enum class HudStatus { Idle, Hidden, Unavailable, Restored, Pending };

// Only the Unity thread can own or release a group's original opacity.
class HudVisibility {
    Weak handle{};
    float saved{};
    std::uint64_t checkAt{};
    bool owned{};
    void forget(UnityScene &scene);
public:
    HudStatus update(UnityScene &scene,bool held,std::uint64_t now);
    bool tracking() const {return handle!=0;}
};

// The renderer publishes short-lived requests. Unity never reads key state.
class HudShortcut {
    std::string key;
    bool blocked{};
    std::atomic<std::uint64_t> until{};
    std::atomic<HudStatus> status{HudStatus::Idle};
    HudStatus reported=HudStatus::Idle;
    HudVisibility visibility;
public:
    void configure(const Scripts &scripts,std::ostream &log);
    void sample(const Frame &input,std::uint64_t now);
    void cancel() {until.store(0);blocked=true;}
    void canvas(UnityScene &scene,std::uint64_t now);
    void report(std::ostream &log,bool unavailable);
    bool enabled() const {return !key.empty();}
    bool hiding() const {return status.load()==HudStatus::Hidden;}
};
}
}
