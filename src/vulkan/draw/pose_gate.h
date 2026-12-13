#pragma once
#include "rig/pose_links.h"
#include "vulkan/resources/buffers.h"
#include <optional>

namespace ef {struct DrawArgs;}
namespace ef::vk {
struct BatchDraw;

// Only private, unsubmitted HOST_COHERENT ranges belonging to this
// command buffer are writable. Neither script snapshots nor ordinary
// descriptor uploads participate in late binding.
class PoseGates {
    struct Patch {
        rig::Ticket token;
        unsigned char *dest;
        size_t src,span,bytes;
        u32 missing;
    };
    struct Pending {
        std::vector<Patch> patches;
        unsigned char *args{};
        std::vector<u32> instances;
        bool accept(const rig::PoseArrival &source);
    };
    friend class PoseUploads;
    std::vector<Pending> pending;
    bool active{};
    uint64_t serial{};
public:
    void begin(bool allow) {pending.clear();active=allow;serial=0;}
    uint64_t identity(uint64_t &next) {
        if (active && !serial) serial=++next;
        return serial;
    }
    void publish(const rig::PoseLinks &links);
};

class PoseUploads {
    struct Upload {
        const Bytes *source;
        size_t bytes;
        Bound bound;
    };
    std::vector<Upload> uploads;
    PoseGates::Pending gate;
    std::span<const rig::PoseWait> waits;
public:
    explicit PoseUploads(std::span<const rig::PoseWait> needs):waits(needs) {}
    std::optional<Bound> bind(VkCommandBuffer cmd,const View &v,size_t minimum,bool readOnly);
    std::optional<Bound> arm(VkCommandBuffer cmd,PoseGates &pass,const DrawArgs &game,std::span<BatchDraw> batch);
};
} // namespace ef::vk
