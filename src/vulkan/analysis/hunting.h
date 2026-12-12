#pragma once
#include "efmi/rules.h"
#include <atomic>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>

namespace ef::vk {
struct CommandState;
struct GraphicsPipeline;
struct DrawSelector {
    std::optional<u32> ib,vs,ps,count,first,start;
    bool enabled{};
    unsigned frames=1;
    bool valid=true;
    bool specific() const {return (ib && count && first) || (vs && ps && count);}
    static DrawSelector parse(std::string_view text);
};

struct DrawEvent {
    u32 count,instances,first,start;
    int base{};
    bool indexed{};
    std::optional<u32> hash;
};

// Opt-in, bounded recording. Only the cheap flag for non-indexed draws
// is read outside the runtime lock.
class Hunting {
    DrawSelector filter;
    bool previous{},suppress{};
    unsigned remaining{},seen{},recorded{},dropped{};
    std::string rows;
    std::atomic_bool plain{};
    void append(const CommandState &,const GraphicsPipeline &,const DrawEvent &,bool skip);
public:
    void configure(const std::filesystem::path &base,std::ostream &log);
    void advance(u32 frame,std::ostream &log,bool focused,bool capture,bool hide);
    bool enabled() const {return filter.enabled;}
    bool active() const {return remaining || suppress;}
    bool candidate(u32 count,u32 first,u32 start) const {
        return active() && (!filter.count || *filter.count==count) && (!filter.first || *filter.first==first) &&
               (!filter.start || *filter.start==start);
    }
    bool nonindexed() const {return plain.load(std::memory_order_relaxed);}
    bool consider(const CommandState &s,const DrawEvent &event);
};
} // namespace ef::vk
