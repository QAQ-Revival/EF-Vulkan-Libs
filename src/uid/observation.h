#pragma once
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
public:
    struct Request {
        std::uint64_t value{};
        unsigned settings() const {return unsigned(value)&63;}
        bool operator==(const Request &) const=default;
    };
    struct Snapshot {
        Request request;
        Observation masks;
        bool operator==(const Snapshot &) const=default;
    };
private:
    // One atomic keeps the generation, six settings bits and three masks
    // together. Only the render thread changes the request.
    std::atomic<std::uint64_t> word{};
    static Snapshot decode(std::uint64_t v) {
        return {{v>>9},{unsigned(v)&7,unsigned(v>>3)&7,unsigned(v>>6)&7}};
    }
public:
    Request request() const {return {word.load(std::memory_order_acquire)>>9};}
    Snapshot snapshot() const {return decode(word.load(std::memory_order_acquire));}
    Snapshot select(unsigned settings) {
        auto old=snapshot();
        if (old.request.settings()==settings) return old;
        const auto next=(((old.request.value>>6)+1)<<6) | (settings&63);
        return decode(word.exchange(next<<9,std::memory_order_acq_rel));
    }
    bool record(Request applied,Observation masks) {
        auto old=word.load(std::memory_order_acquire);
        if (old>>9!=applied.value) return false;
        const auto next=old | (masks.seen&7) | ((masks.hidden&7)<<3) | ((masks.restored&7)<<6);
        // Only the UI thread records events. A failed exchange means the
        // render thread has already moved to another generation.
        return next==old || word.compare_exchange_strong(old,next,std::memory_order_release);
    }
};
}
