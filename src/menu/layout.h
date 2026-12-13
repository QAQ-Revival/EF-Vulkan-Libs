#pragma once
#include "controller.h"
#include <algorithm>
#include <cmath>

namespace ef::menu {
inline bool usable(Rect r) {
    return r.width>0 && r.height>0 && std::isfinite(r.width) && std::isfinite(r.height) &&
           std::isfinite(r.x) && std::isfinite(r.y);
}
inline bool contains(Rect r,Point p) {
    return p.x>=r.x && p.x<r.x+r.width && p.y>=r.y && p.y<r.y+r.height;
}
inline Rect scaled(Rect r,Point by) {
    return {r.x*by.x,r.y*by.y,r.width*by.x,r.height*by.y};
}

// Mouse coordinates and item bounds share the same top-left pixel space.
// A panel may use a fixed design resolution inside a movable viewport.
struct Geometry {
    const Input &input;
    Rect canvas,opener{};
    Point design;
    Geometry(const Definition &d,const Input &event):input(event) {
        auto viewport=event.viewport;
        canvas=d.canvas.unit==Unit::Pixels?d.canvas.rect:scaled(d.canvas.rect,viewport);
        if (d.canvasExpressions && event.active && event.focused) {
            const auto &e=*d.canvasExpressions;
            if (!event.scalar) canvas={};
            else canvas=scaled({event.scalar(e[0]),event.scalar(e[1]),event.scalar(e[2]),event.scalar(e[3])},viewport);
        }
        design={d.design.x>0?d.design.x:canvas.width,d.design.y>0?d.design.y:canvas.height};
        if (d.opener && event.active && event.focused && event.character) {
            if (!d.screenOpener) opener=pixels(d.opener->area);
            else if (event.scalar) {
                const auto &e=*d.screenOpener;
                opener=scaled({event.scalar(e[0]),event.scalar(e[1]),event.scalar(e[2]),event.scalar(e[3])},viewport);
            }
        }
    }
    Rect pixels(Area area) const {
        Point scale{canvas.width,canvas.height};
        if (area.unit==Unit::Pixels) {scale.x/=design.x;scale.y/=design.y;}
        auto r=scaled(area.rect,scale);
        r.x+=canvas.x;r.y+=canvas.y;
        return r;
    }
    bool condition(Id id) const {
        if (id==none) return true;
        if (!input.scalar) return false;
        const auto x=input.scalar(id);
        return std::isfinite(x) && x!=0;
    }
    bool visible(const Control &c,Id page) const {
        return c.visible && (c.page==none || c.page==page) && condition(c.visibleIf);
    }
    bool enabled(const Control &c) const {return c.enabled && condition(c.enabledIf);}
    Rect full(const Control &c) const {
        auto area=c.area;
        if (c.dx!=none || c.dy!=none) {
            if (!input.scalar) return {};
            area.rect.x+=input.scalar(c.dx);
            area.rect.y+=input.scalar(c.dy);
        }
        return pixels(area);
    }
    Rect bounds(const Control &c,Rect *uv=nullptr) const {
        auto r=full(c);
        if (!usable(r)) return {};
        if (!c.clip) return r;
        const auto clip=pixels(*c.clip);
        const auto x=std::max(clip.x,r.x),y=std::max(clip.y,r.y);
        const auto w=std::min(clip.x+clip.width,r.x+r.width)-x;
        const auto h=std::min(clip.y+clip.height,r.y+r.height)-y;
        if (w<=0 || h<=0) return {};
        if (uv) *uv={(x-r.x)/r.width,(y-r.y)/r.height,w/r.width,h/r.height};
        return {x,y,w,h};
    }
    Point pointer(Point pad) const {
        return {canvas.x+pad.x*canvas.width/design.x,canvas.y+pad.y*canvas.height/design.y};
    }
};
}
