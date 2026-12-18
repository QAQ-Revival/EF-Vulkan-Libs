#pragma once
#include "visibility.h"
#include <atomic>
#include <cstdint>

namespace ef::uid {
struct Observation {
    unsigned seen{},hidden{},restored{};
    bool operator==(const Observation &) const=default;
};

// One window per settings change, including switching away and back before
// the next UI tick. Observations do not authorise legacy script takeover.
class ObservationWindow {
    static constexpr unsigned samples=3*targetBits;
public:
    static constexpr unsigned selectionBits=2*targetBits,selectionMask=(1u<<selectionBits)-1;
    struct Request {
        std::uint64_t value{};
        unsigned settings() const {return unsigned(value)&selectionMask;}
        bool operator==(const Request &) const=default;
    };
    struct Snapshot {
        Request request;
        Observation masks;
        bool operator==(const Snapshot &) const=default;
    };
private:
    // One atomic keeps the generation, selected settings and three masks
    // together. Only the render thread changes the request.
    std::atomic<std::uint64_t> word{};
    static Snapshot decode(std::uint64_t v) {
        return {{v>>samples},{unsigned(v)&targetMask,unsigned(v>>targetBits)&targetMask,
                             unsigned(v>>(targetBits*2))&targetMask}};
    }
public:
    Request request() const {return {word.load(std::memory_order_acquire)>>samples};}
    Snapshot snapshot() const {return decode(word.load(std::memory_order_acquire));}
    Snapshot select(unsigned settings) {
        auto old=snapshot();
        if (old.request.settings()==settings) return old;
        const auto next=(((old.request.value>>selectionBits)+1)<<selectionBits) | (settings&selectionMask);
        return decode(word.exchange(next<<samples,std::memory_order_acq_rel));
    }
    bool record(Request applied,Observation masks) {
        auto old=word.load(std::memory_order_acquire);
        if (old>>samples!=applied.value) return false;
        const auto next=old | (masks.seen&targetMask) | ((masks.hidden&targetMask)<<targetBits) |
                        ((masks.restored&targetMask)<<(targetBits*2));
        // Only the UI thread records events. A failed exchange means the
        // render thread has already moved to another generation.
        return next==old || word.compare_exchange_strong(old,next,std::memory_order_release);
    }
};
}
