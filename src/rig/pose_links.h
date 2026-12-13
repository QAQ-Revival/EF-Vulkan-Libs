#pragma once
#include "efmi/resources.h"

namespace ef::rig {
// A ticket is created by one script VM for one actor, component and frame.
// Its lifetime is independent of both the VM and the command recording.
struct PoseTicket {};
using Ticket=std::shared_ptr<const PoseTicket>;

struct PoseWait {
    Ticket ticket;
    std::shared_ptr<const Bytes> target;
    size_t source{},destination{},span{},bytes{};
    u32 missing{};
};
struct PoseArrival {
    Ticket ticket;
    View palette;
    u32 written{};
};
struct PoseLinks {
    std::vector<PoseWait> waits;
    std::vector<PoseArrival> arrivals;
};
} // namespace ef::rig
