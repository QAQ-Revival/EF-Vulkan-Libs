#include "game/camera_settings.h"
#include "script/virtual_key.h"
#include <cmath>
#include <string>
#include <windows.h>

namespace {
using namespace ef::camera;
bool approx(float a,float b,float e=1e-4f) {return std::abs(a-b)<e;}
bool approx(Vec3 a,Vec3 b,float e=1e-4f) {return approx(a.x,b.x,e) && approx(a.y,b.y,e) && approx(a.z,b.z,e);}
float degrees(float fov,float z) {return 2*std::atan(std::tan(fov*pi/360)/z)*180/pi;}

int math() {
    // Unity axes: yaw right turns forward to +X, pitch down to -Y, roll left lifts +X.
    if (!approx(rotate(euler(0,90,0),{0,0,1}),{1,0,0}) || !approx(rotate(euler(90,0,0),{0,0,1}),{0,-1,0}) ||
        !approx(rotate(euler(0,0,90),{1,0,0}),{0,1,0})) return 1;
    // Quaternion.Euler applies roll, then pitch, then yaw.
    const auto q=euler(30,40,50);
    if (!approx(rotate(q,{1,0,0}),rotate(euler(0,40,0),rotate(euler(30,0,0),rotate(euler(0,0,50),{1,0,0}))))) return 2;
    const Pose base{{1,2,3},euler(0,90,0),60};
    Offset o;
    o.move={0,0,1};
    o.zoom=2;
    const auto p=apply(base,o);
    if (!approx(p.position,{2,2,3}) || !approx(p.fov,degrees(60,2)) || !same_rotation(p.rotation,base.rotation)) return 3;
    if (zoomed(60,1000)!=minFov || zoomed(60,0.001f)!=maxFov) return 4;
    if (!approx(zoomed(60,clamp_zoom(60,1e6f)),minFov,1e-3f) || !approx(zoomed(60,clamp_zoom(60,1e-6f)),maxFov,1e-3f) ||
        clamp_zoom(60,2)!=2) return 5;
    const Quat flipped{-base.rotation.x,-base.rotation.y,-base.rotation.z,-base.rotation.w};
    if (!same(base,{base.position,flipped,base.fov}) || same(base,{{1,2,3.001f},base.rotation,60}) ||
        same(base,{base.position,base.rotation,60.001f}) || same(base,{base.position,euler(0,90.5f,0),60})) return 6;
    return 0;
}

int overlay() {
    Rig rig;
    rig.on=true;
    rig.offset.move={0,0,1};
    rig.offset.yaw=10;
    rig.offset.zoom=2;
    Overlay ov;
    const Pose game{{0,0,0},euler(0,0,0),60};
    Pose target;
    if (!ov.update(game,rig,target) || !same(target,apply(game,rig.offset))) return 10;
    const auto written=target;
    // Unchanged camera: no second write, same result, in any hook order.
    for (int i=0;i<3;++i) if (ov.update(written,rig,target) || !same(target,written)) return 11;
    // A new offset applies to the remembered game pose, not to the written
    // one. The move is in the game camera's frame.
    rig.offset.move={0,0,2};
    if (!ov.update(written,rig,target) || !approx(target.position,{0,0,2})) return 12;
    // The game rewrites only its position: rotation and zoom must not compound.
    Pose partial=target;
    partial.position={5,0,0};
    if (!ov.update(partial,rig,target) || !approx(target.position,{5,0,2}) ||
        !same_rotation(target.rotation,euler(0,10,0)) || !approx(target.fov,degrees(60,2))) return 13;
    // Hand back: the game pose where the camera still shows the overlay.
    Pose restored;
    if (!ov.restore(target,restored) || !same(restored,{{5,0,0},game.rotation,60}) || ov.valid) return 14;
    if (ov.restore(target,restored)) return 15;
    // The game rewrote everything since: nothing to hand back.
    ov.update(game,rig,target);
    if (ov.restore({{9,9,9},euler(0,45,0),70},restored)) return 16;
    // Locked: the frozen pose, whatever the game writes.
    rig.locked=true;
    rig.frozen={{1,1,1},euler(0,0,0),50};
    rig.offset={};
    ov.update({{7,7,7},euler(0,30,0),40},rig,target);
    if (!same(target,rig.frozen)) return 17;
    return 0;
}

int rig() {
    Rig r;
    const Speeds s;
    if (r.step(bit(Toggle),0,s,nullptr)!=TurnedOn || !r.on) return 20;
    if (r.step(bit(Toggle),0,s,nullptr) || !r.on) return 21;
    r.step(0,0,s,nullptr);
    if (r.step(bit(Toggle),0,s,nullptr)!=TurnedOff || r.on) return 22;
    // Off: other keys do nothing.
    r.step(bit(Forward),0.05f,s,nullptr);
    if (!approx(r.offset.move,{0,0,0})) return 23;
    r.step(bit(Toggle),0,s,nullptr);
    r.step(bit(Forward),0.05f,s,nullptr);
    if (!approx(r.offset.move,{0,0,0.075f})) return 24;
    // One frame never integrates more than 0.1 s.
    r.step(bit(Forward),1,s,nullptr);
    if (!approx(r.offset.move,{0,0,0.225f})) return 25;
    r.step(bit(Reset),0,s,nullptr);
    if (!approx(r.offset.move,{0,0,0}) || r.offset.zoom!=1) return 26;
    r.step(bit(YawRight),0.1f,s,nullptr);
    if (!approx(r.offset.yaw,4.5f)) return 27;
    r.step(bit(PitchUp)|bit(RollLeft),0.1f,s,nullptr);
    if (!approx(r.offset.pitch,-4.5f) || !approx(r.offset.roll,4.5f)) return 28;
    // Speed steps are edges and stop at 8x.
    for (int i=0;i<5;++i) {r.step(bit(Faster),0,s,nullptr);r.step(0,0,s,nullptr);}
    if (r.factor()!=8) return 29;
    for (int i=0;i<8;++i) {r.step(bit(Slower),0,s,nullptr);r.step(0,0,s,nullptr);}
    if (r.factor()!=0.125f) return 30;
    r.speed=0;
    // Moves follow the turned view.
    r.offset={};
    r.offset.yaw=90;
    r.step(bit(Forward),0.1f,s,nullptr);
    if (!approx(r.offset.move,{0.15f,0,0})) return 31;
    r.step(bit(ZoomIn),0.1f,s,nullptr);
    if (!approx(r.offset.zoom,std::pow(1.5f,0.1f))) return 32;
    // Angles stay within one turn.
    r.offset.yaw=179;
    r.step(bit(YawRight),0.1f,s,nullptr);
    if (!approx(r.offset.yaw,-176.5f)) return 33;

    // Lock freezes the shown pose and keeps the relative offset for later.
    r.offset={};
    r.offset.move={0,0,1};
    const Pose base{{0,0,0},euler(0,0,0),60};
    if (r.step(bit(Lock),0,s,nullptr)!=NoEvent || r.locked) return 34;
    r.step(0,0,s,nullptr);
    if (r.step(bit(Lock),0,s,&base)!=Locked || !r.locked || !approx(r.frozen.position,{0,0,1}) ||
        !approx(r.offset.move,{0,0,0})) return 35;
    r.step(bit(Up),0.1f,s,&base);
    if (!approx(apply(r.frozen,r.offset).position,{0,0.15f,1})) return 36;
    r.step(0,0,s,&base);
    if (r.step(bit(Lock),0,s,&base)!=Unlocked || r.locked || !approx(r.offset.move,{0,0,1})) return 37;
    r.step(0,0,s,&base);
    r.step(bit(Lock),0,s,&base);
    if (r.stop()!=TurnedOff || r.on || r.locked || !approx(r.offset.move,{0,0,1})) return 38;
    if (r.stop()!=NoEvent) return 39;
    return 0;
}

int settings() {
    const Settings d;
    if (d.present || !d.enabled || d.keys[Toggle] || d.keys[Forward]!=VK_UP || d.keys[Up]!=VK_PRIOR ||
        d.keys[YawLeft]!=VK_NUMPAD4 || d.keys[ZoomIn]!=VK_ADD || d.keys[Faster]!=VK_MULTIPLY ||
        d.keys[Reset]!=VK_NUMPAD5 || d.keys[Lock]!=VK_NUMPAD0 || d.speeds.move!=1.5f) return 40;
    using ef::virtual_key;
    if (virtual_key("a")!='A' || virtual_key("7")!='7' || virtual_key("vk_f7")!=VK_F7 || virtual_key("f24")!=VK_F24 ||
        virtual_key("f25") || virtual_key("numpad9")!=VK_NUMPAD9 || virtual_key("numpad10") ||
        virtual_key("xbutton1")!=VK_XBUTTON1 || virtual_key("/")!=VK_OEM_2 || virtual_key("") ||
        virtual_key("nothing") || virtual_key(";")!=(VkKeyScanA(';')&255)) return 41;
    auto s=parse_settings("\xef\xbb\xbf; free camera\r\n[camera]\r\ntoggle = vk_f7\r\nenabled=on\r\n");
    if (!s.valid || !s.present || !s.enabled || s.keys[Toggle]!=VK_F7 || s.toggle!="f7" || s.keys[Back]!=VK_DOWN) return 42;
    s=parse_settings("[camera]\nenabled=off\nforward=w\nback=s\nleft=a\nright=d\nup=off\n"
                     "move_speed=3\nturn_speed=90.5\nzoom_speed=2\n");
    if (!s.valid || s.enabled || s.keys[Forward]!='W' || s.keys[Right]!='D' || s.keys[Up] ||
        s.speeds.move!=3 || s.speeds.turn!=90.5f || s.speeds.zoom!=2) return 43;
    if (!parse_settings("[camera]\n").valid) return 44;
    for (const char *bad:{"","toggle=f7\n","[camera]\ntoggle=f10\n","[camera]\ntoggle=f7\ntoggle=f8\n",
                          "[camera]\nfly=up\n","[camera]\nforward=nothing\n","[camera]\nenabled=yes\n",
                          "[camera]\ntoggle=up\n","[camera]\nforward=down\n","[camera]\nmove_speed=0\n",
                          "[camera]\nzoom_speed=1\n","[camera]\nturn_speed=fast\n","[camera]\nmove_speed=1e9\n",
                          "[camera]\ntoggle\n","[other]\ntoggle=f7\n","[camera]\n[camera]\n","[camera]\n\xff\n"})
        if (parse_settings(bad).valid) return 45;
    if (parse_settings("[camera]\n;"+std::string(4096,'x')).valid) return 46;
    // A rebound default frees its key for another action.
    s=parse_settings("[camera]\nforward=w\ntoggle=up\n");
    if (!s.valid || s.keys[Toggle]!=VK_UP) return 47;
    return 0;
}
}

int main() {
    if (const int r=math()) return r;
    if (const int r=overlay()) return r;
    if (const int r=rig()) return r;
    return settings();
}
