#pragma once
#include <cstdint>
#include <utility>

namespace ef {
// A short press can fall entirely between two game frames. Only game
// frames consume the pending edge, even when DLSS presents extra images.
struct MenuKey {
    bool held{},pending{};
    void sample(bool down) {
        if (down && !held) pending=true;
        held=down;
    }
    bool consume() {
        return std::exchange(pending,false) || held;
    }
};

// A generated image can arrive while recording the next game frame. A
// recording is not a frame boundary. Prefer Reflex present IDs, then
// submitted graphics work, falling back to ordinary presentation if neither
// signal is available.
struct FrameClock {
    using Tick=uint64_t;
    Tick markerId{},markerTime{},submitTime{};
    bool drew=true,submitted{},markerSeen{},submitSeen{};
    uint32_t owner{},peak{};
    bool marker(Tick id,Tick now) {
        if (markerSeen && id==markerId && now-markerTime<500) return false;
        markerSeen=true;markerId=id;markerTime=now;
        drew=submitted=false;
        return true;
    }
    void submission(uint32_t thread,uint32_t draws,Tick now) {
        if (!draws) return;
        if (owner && thread!=owner && now-submitTime<500 && draws<peak/8) return;
        if (!owner || thread!=owner) {owner=thread;peak=draws;}
        else if (draws>peak) peak=draws;
        else if (peak>16) peak-=peak/16;
        submitTime=now;
        submitted=submitSeen=true;
    }
    bool present(Tick now) {
        if (markerSeen && now-markerTime<500) return false;
        if (submitSeen && now-submitTime<500 && !submitted) return false;
        if (!submitted && !drew) return false;
        submitted=drew=false;
        return true;
    }
};
}
