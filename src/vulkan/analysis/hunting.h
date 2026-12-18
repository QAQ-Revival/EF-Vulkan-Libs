#pragma once
#include "efmi/rules.h"
#include "temporary_capture.h"
#include <atomic>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>

namespace ef::vk {
struct CommandState;
struct GraphicsPipeline;
struct DrawSelector {
    std::optional<u32> ib,vs,ps,count,first,start,instances,width,height,outputs;
    std::optional<int> base;
    std::optional<bool> indexed;
    bool enabled{};
    bool readArguments{},temporary{};
    unsigned frames=1;
    bool valid=true;
    bool specific() const {return (ib && count && first) || (vs && ps && count);}
    bool filtered() const {
        return ib || vs || ps || count || first || start || instances || width || height || outputs || base || indexed;
    }
    static DrawSelector parse(std::string_view text);
    bool matches(const CommandState &state,const GraphicsPipeline &pipeline) const;
};

struct DrawEvent {
    u32 count,instances,first,start;
    int base{};
    bool indexed{};
    std::optional<u32> hash;
    u32 indirect{}; // One-based position, zero for direct commands.
    const char *preserved{};
};

struct HuntResult {
    const char *action;
    const char *failure{};
    size_t packet{};
    u32 custom{},retained{},variant{},game{},layers{};
};

// Opt-in, bounded recording. Only the cheap flag for non-indexed draws
// is read outside the runtime lock.
class Hunting {
    DrawSelector filter;
    TemporaryCapture request;
    bool previous{},suppress{};
    unsigned remaining{},seen{},recorded{},dropped{};
    std::string rows;
    uint64_t sequence{},pending{};
    u32 inspected{},unresolved{};
    uint64_t uninspected{};
    std::atomic_bool plain{},snapshot{};
    u32 sampled{};
    static constexpr size_t limit=4u*1024*1024;
    bool append(const CommandState &,const GraphicsPipeline &,const DrawEvent &,bool skip);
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
    void unknown_indirect() {if (remaining) ++unresolved;}
    bool reads_arguments() const {return snapshot.load(std::memory_order_relaxed);}
    const DrawSelector *arguments() const {
        return remaining && filter.readArguments && sampled<256?&filter:nullptr;
    }
    u32 reserve_arguments(u32 count);
    u32 indirect_limit(u32 count);
    bool consider(const CommandState &s,const DrawEvent &event,uint64_t *receipt=nullptr);
    void resolve(uint64_t receipt,const HuntResult &result) noexcept;
};
} // namespace ef::vk
