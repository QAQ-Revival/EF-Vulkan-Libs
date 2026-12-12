#pragma once
#include <cstdint>
#include <utility>
#include <algorithm>
#include <array>
#include <vector>

namespace ef {
struct FrameTimes {
    uint64_t last{};
    std::vector<uint64_t> intervals;
    void note(uint64_t now) {
        if (last && now>last) intervals.push_back(now-last);
        last=now;
    }
    std::array<double,3> report() {
        if (intervals.empty()) return {};
        std::sort(intervals.begin(),intervals.end());
        auto ms=[&](size_t percentile) {return intervals[(intervals.size()*percentile-1)/100]/1e6;};
        std::array<double,3> result={ms(50),ms(95),ms(99)};
        intervals.clear();
        return result;
    }
};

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

// A generated present can arrive between two passes of the next frame.
// Consume completed render submissions before the next script starts, or
// on the first present if it comes sooner. Never use a generated present
// to advance a script batch whose commands are still being recorded.
struct FrameClock {
    using Tick=uint64_t;
    Tick markerId{},markerTime{},submitTime{};
    bool drew=true,submitted{},markerSeen{},submitSeen{};
    uint32_t owner{},peak{};
    uintptr_t scriptQueue{};
    bool recording{},scriptBatch{},ready{},advanced{};
    uint32_t batches{},signalled{},handoffs{},duringRecording{};
    bool recentMarker(Tick now) const {return markerSeen && now-markerTime<500;}
    void consume() {submitted=scriptBatch=ready=false;}
    bool marker(Tick id,Tick now) {
        if (id==markerId && recentMarker(now)) return false;
        markerSeen=true;markerId=id;markerTime=now;
        drew=recording=false;
        consume();
        return !std::exchange(advanced,false);
    }
    void submission(uint32_t thread,uint32_t draws,Tick now,bool scripts=false,bool signals=false,uintptr_t queue=0) {
        // A last batch can consist only of the signal for presentation.
        if (signals && scriptBatch && !recording && thread==owner && queue==scriptQueue) ready=true;
        if (!draws) return;
        if (!scripts && owner && thread!=owner && now-submitTime<500 && draws<=peak) return;
        if (!owner || thread!=owner) {owner=thread;peak=draws;}
        else if (draws>peak) peak=draws;
        else if (peak>16) peak-=peak/16;
        submitTime=now;
        submitSeen=true;
        if (scripts) {
            ++batches;
            if (signals) ++signalled;
            recording=false;
            scriptBatch=true;
            scriptQueue=queue;
            ready=signals;
        }
        if (signals || scripts || !advanced) submitted=true;
    }
    bool before_script(Tick now) {
        recording=drew=true;
        if (!ready || advanced || recentMarker(now)) return false;
        consume();
        advanced=true;
        ++handoffs;
        return true;
    }
    bool present(Tick now) {
        if (recentMarker(now)) return false;
        if (std::exchange(advanced,false)) return false;
        if (submitSeen && now-submitTime<500) {
            if (recording) {++duringRecording;return false;}
            if (!submitted) return false;
        }
        if (!submitted && !drew) return false;
        consume();
        drew=recording=false;
        return true;
    }
};
}
