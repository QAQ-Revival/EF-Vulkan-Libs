#pragma once
#include "observation.h"
#include "settings.h"
#include <array>
#include <cstdint>

namespace ef::uid {
using Object=void *;
using Weak=std::uint32_t;

// Unity UI thread only. No access to displayed strings is needed.
struct Scene {
    virtual Object find(Target target)=0;
    virtual Target identify_object(Object object)=0;
    virtual Weak watch(Object object)=0;
    // A null result means the component expired. On query errors keep
    // the saved visibility until a later frame can retry the lookup.
    virtual bool resolve(Weak handle,Object &result)=0;
    virtual bool matches(Weak handle,Object object) {
        Object result{};
        return resolve(handle,result) && result==object;
    }
    virtual void release(Weak handle)=0;
    virtual bool active(Object object)=0;
    virtual bool read(Object object,Display &state)=0;
    // Success includes a readback of both fields matching the requested state.
    virtual bool change(Object object,Display before,Display after)=0;
protected:
    ~Scene()=default;
};

class Controller {
    struct Tracked {
        Weak handle{};
        Target target{};
        Visibility visibility;
        bool confirmed{};
    };
    std::array<Tracked,24> tracked{};
    Settings settings;
    unsigned failed{},hidden{},restored{};
    std::uint64_t nextSearch{};
    void forget(Scene &scene,Tracked &item);
    void sync(Scene &scene,Tracked &item,Object object,bool enabled);
    void observe(Scene &scene,Object object);
public:
    void frame(Scene &scene,Settings next,std::uint64_t now);
    void before_mesh(Scene &scene,Object object);
    bool tracking() const;
    unsigned controlled() const;
    Observation observation() const; // Last frame or mesh callback only.
};
}
