#pragma once
#include "scripts.h"

namespace ef {
namespace script {struct Machine;}

// The target and sampled views refer to the same recorded versions. A null
// packet clears the private image. Depth-copy batches only accept zero.
struct TargetCommand {
    size_t beforeDraw{};
    View color,depth;
    std::unique_ptr<const Packet> packet;
    std::array<float,4> clearColor{};
};

// One synchronous transaction for one script invocation. The consumer
// must preflight the entire span, including the ordering of ordinary draws.
// Never emit partial commands or retain borrowed game mappings. Returning
// false restores the script and leaves the original draw available.
class RedirectBatch {
    friend struct script::Machine;
    struct Scene {
        u32 frame{},width{},height{};
        uint64_t color{},depth{};
        bool operator==(const Scene &) const=default;
    };
    Scene pendingScene{},stagedScene{};
    std::vector<TargetCommand> commands;
    bool active{};
    const bool privateOnly;
    bool capture(const Input &source,u32 frame);
    bool matchesCopy(const Input &copy,u32 frame) const;
    bool finish(const Input &source,const Output &ordinary,u32 frame);
    bool clear(size_t before,const View &image,const std::array<float,4> &color);
    bool stage(size_t before,const std::array<View,9> &targets,std::unique_ptr<Packet> packet);
    virtual bool accept(const Input &source,const Output &ordinary,std::span<const TargetCommand> batch) noexcept=0;
public:
    explicit RedirectBatch(bool privateColours=false):privateOnly(privateColours) {}
    virtual ~RedirectBatch()=default;
    // The recording owner must retire the batch on reset, reload or device loss.
    void retire() noexcept {if (!active) pendingScene={};}
    class Scope {
        RedirectBatch *batch;
    public:
        explicit Scope(RedirectBatch *b):batch(b && !b->active?b:nullptr) {
            if (batch) batch->active=true;
        }
        Scope(const Scope &)=delete;
        Scope &operator=(const Scope &)=delete;
        bool owns(const RedirectBatch *b) const {return b==batch;}
        bool pending() const {return batch && !batch->commands.empty();}
        bool finish(const Input &source,const Output &ordinary,u32 frame) const {
            return !pending() || batch->finish(source,ordinary,frame);
        }
        ~Scope() {
            if (batch) {batch->commands.clear();batch->stagedScene={};batch->active=false;}
        }
    };
};
}
