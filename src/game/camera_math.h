#pragma once
#include <algorithm>
#include <cmath>

// Engine-free part of the free camera. Unity conventions: left-handed,
// +X right, +Y up, +Z forward, quaternions stored x,y,z,w, angles in degrees.
namespace ef::camera {
// Same layout as UnityEngine.Vector3 and Quaternion, so the generated
// entries can take and return them by value under the Win64 convention.
struct Vec3 {float x,y,z;};
struct Quat {float x,y,z,w;};
static_assert(sizeof(Vec3)==12 && sizeof(Quat)==16);

inline constexpr float pi=3.14159265358979f;
inline constexpr float minFov=1,maxFov=150;

inline Vec3 operator+(Vec3 a,Vec3 b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec3 operator-(Vec3 a,Vec3 b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Vec3 operator*(Vec3 a,float s) {return {a.x*s,a.y*s,a.z*s};}
inline float dot(Vec3 a,Vec3 b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec3 cross(Vec3 a,Vec3 b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}

// Hamilton product, as Unity's operator*: a*b applies b first.
inline Quat operator*(Quat a,Quat b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            a.w*b.y+a.y*b.w+a.z*b.x-a.x*b.z,
            a.w*b.z+a.z*b.w+a.x*b.y-a.y*b.x,
            a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
inline float dot(Quat a,Quat b) {return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}
inline Quat normalize(Quat q) {
    const float n=std::sqrt(dot(q,q));
    return n>0?Quat{q.x/n,q.y/n,q.z/n,q.w/n}:Quat{0,0,0,1};
}
inline Vec3 rotate(Quat q,Vec3 v) {
    const Vec3 u{q.x,q.y,q.z};
    const auto t=cross(u,v)*2;
    return v+t*q.w+cross(u,t);
}
inline Quat axis_angle(Vec3 axis,float degrees) {
    const float h=degrees*pi/360;
    const float s=std::sin(h);
    return {axis.x*s,axis.y*s,axis.z*s,std::cos(h)};
}
// Quaternion.Euler order: roll about Z, then pitch about X, then yaw about Y.
// Positive pitch looks down, positive yaw turns right, positive roll tilts left.
inline Quat euler(float pitch,float yaw,float roll) {
    return axis_angle({0,1,0},yaw)*axis_angle({1,0,0},pitch)*axis_angle({0,0,1},roll);
}

inline float half_tan(float fov) {return std::tan(fov*pi/360);}
// Vertical field of view after magnifying by z.
inline float zoomed(float fov,float z) {
    return std::clamp(std::atan(half_tan(fov)/z)*360/pi,minFov,maxFov);
}
// The magnification range that keeps a base view within the limits, so
// holding a zoom key past a limit does not wind up an unseen factor.
inline float clamp_zoom(float fov,float z) {
    const float t=half_tan(std::clamp(fov,minFov,maxFov));
    return std::clamp(z,t/half_tan(maxFov),t/half_tan(minFov));
}

struct Pose {
    Vec3 position{};
    Quat rotation{0,0,0,1};
    float fov=60;
};
inline bool same_position(Vec3 a,Vec3 b) {const auto d=a-b;return dot(d,d)<1e-8f;}
// The engine re-normalises and may flip the sign of what it reads back.
inline bool same_rotation(Quat a,Quat b) {return std::abs(dot(a,b))>1-1e-6f;}
inline bool same_fov(float a,float b) {return std::abs(a-b)<1e-4f;}
inline bool same(const Pose &a,const Pose &b) {
    return same_position(a.position,b.position) && same_rotation(a.rotation,b.rotation) && same_fov(a.fov,b.fov);
}

// Offset in the base camera's own frame.
struct Offset {
    Vec3 move{};
    float yaw{},pitch{},roll{},zoom=1;
    Quat turn() const {return euler(pitch,yaw,roll);}
};
inline Pose apply(const Pose &base,const Offset &o) {
    return {base.position+rotate(base.rotation,o.move),normalize(base.rotation*o.turn()),zoomed(base.fov,o.zoom)};
}

enum Action : unsigned {
    Forward,Back,Left,Right,Up,Down,YawLeft,YawRight,PitchUp,PitchDown,RollLeft,RollRight,ZoomIn,ZoomOut,
    // Edge-triggered from here on.
    Faster,Slower,Reset,Lock,Toggle,ActionCount
};
inline constexpr unsigned bit(Action a) {return 1u<<a;}

struct Speeds {float move=1.5f,turn=45,zoom=1.5f;};

enum Event : unsigned {NoEvent=0,TurnedOn=1,TurnedOff=2,Locked=4,Unlocked=8};

// Key state of the free camera. Main thread only in the runtime.
struct Rig {
    bool on{},locked{};
    // log2 of the speed factor.
    int speed{};
    Offset offset,saved;
    // Absolute pose while locked; the offset then moves it along its own axes.
    Pose frozen;
    unsigned previous{};
    float factor() const {return std::ldexp(1.f,speed);}

    // Switching off leaves a lock and keeps the relative offset for later.
    unsigned stop() {
        if (!on) return NoEvent;
        on=false;
        if (locked) {offset=saved;locked=false;}
        return TurnedOff;
    }
    // pressed: bit(Action) per key held now. base: the game's latest pose,
    // if known. Held keys integrate over dt seconds, capped at 0.1 s.
    unsigned step(unsigned pressed,float dt,const Speeds &s,const Pose *base) {
        const unsigned edges=pressed&~previous;
        previous=pressed;
        unsigned events=NoEvent;
        if (edges&bit(Toggle)) {
            if (on) events|=stop();
            else {on=true;events|=TurnedOn;}
        }
        if (!on) return events;
        if (edges&bit(Faster)) speed=std::min(speed+1,3);
        if (edges&bit(Slower)) speed=std::max(speed-1,-3);
        if (edges&bit(Reset)) offset={};
        if (edges&bit(Lock)) {
            if (locked) {offset=saved;locked=false;events|=Unlocked;}
            else if (base) {
                frozen=apply(*base,offset);
                saved=offset;
                offset={};
                locked=true;
                events|=Locked;
            }
        }
        const float t=std::clamp(dt,0.f,0.1f)*factor();
        auto axis=[&](Action plus,Action minus) {return float(bool(pressed&bit(plus)))-float(bool(pressed&bit(minus)));};
        const Vec3 local{axis(Right,Left),axis(Up,Down),axis(Forward,Back)};
        offset.move=offset.move+rotate(offset.turn(),local*(s.move*t));
        auto wrap=[](float a) {return a-360*std::floor((a+180)/360);};
        offset.yaw=wrap(offset.yaw+axis(YawRight,YawLeft)*s.turn*t);
        offset.pitch=wrap(offset.pitch+axis(PitchDown,PitchUp)*s.turn*t);
        offset.roll=wrap(offset.roll+axis(RollLeft,RollRight)*s.turn*t);
        if (const float z=axis(ZoomIn,ZoomOut)) {
            offset.zoom*=std::pow(s.zoom,z*t);
            if (const Pose *view=locked?&frozen:base) offset.zoom=clamp_zoom(view->fov,offset.zoom);
        }
        return events;
    }
};

// Applies the offset once after the game's last write, however often and
// in whichever order the hooks run in one frame. Position, rotation and
// field of view are tracked apart: a game that rewrites only some of them
// must not see the offset compound on the others.
struct Overlay {
    bool valid{};
    // The game's latest pose, and what this module wrote over it.
    Pose base,written;
    // Returns whether target differs from the camera and must be written.
    bool update(const Pose &current,const Rig &rig,Pose &target) {
        if (!valid || !same_position(current.position,written.position)) base.position=current.position;
        if (!valid || !same_rotation(current.rotation,written.rotation)) base.rotation=current.rotation;
        if (!valid || !same_fov(current.fov,written.fov)) base.fov=current.fov;
        target=apply(rig.locked?rig.frozen:base,rig.offset);
        written=target;
        valid=true;
        return !same(target,current);
    }
    // Hands the camera back once: the game pose where the camera still
    // shows what this module wrote, the camera's own value elsewhere.
    bool restore(const Pose &current,Pose &target) {
        if (!valid) return false;
        valid=false;
        target=current;
        if (same_position(current.position,written.position)) target.position=base.position;
        if (same_rotation(current.rotation,written.rotation)) target.rotation=base.rotation;
        if (same_fov(current.fov,written.fov)) target.fov=base.fov;
        return !same(target,current);
    }
};
}
