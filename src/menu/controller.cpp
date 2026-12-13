#include "controller.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace ef::menu {
namespace {
bool usable(Rect r) {
    return r.width>0 && r.height>0 && std::isfinite(r.width) && std::isfinite(r.height) &&
           std::isfinite(r.x) && std::isfinite(r.y);
}
bool contains(Rect r,Point p) {
    return p.x>=r.x && p.x<r.x+r.width && p.y>=r.y && p.y<r.y+r.height;
}
Rect scaled(Rect r,Point by) {
    return {r.x*by.x,r.y*by.y,r.width*by.x,r.height*by.y};
}

// Mouse coordinates and item bounds share the same top-left pixel space.
// A panel may use a fixed design resolution inside a movable viewport.
struct Geometry {
    Rect canvas;
    Point design;
    explicit Geometry(const Definition &d,Point viewport) {
        canvas=d.canvas.unit==Unit::Pixels?d.canvas.rect:scaled(d.canvas.rect,viewport);
        design={d.design.x>0?d.design.x:canvas.width,d.design.y>0?d.design.y:canvas.height};
    }
    Rect pixels(Area area) const {
        Point scale{canvas.width,canvas.height};
        if (area.unit==Unit::Pixels) {scale.x/=design.x;scale.y/=design.y;}
        auto r=scaled(area.rect,scale);
        r.x+=canvas.x;r.y+=canvas.y;
        return r;
    }
    Point pointer(Point pad) const {
        return {canvas.x+pad.x*canvas.width/design.x,canvas.y+pad.y*canvas.height/design.y};
    }
};

float unit(float value) {return std::clamp(value,0.f,1.f);}
struct Invalid {};
}

Changes evaluate(std::span<const Assignment> program,std::span<const float> values,float aspect) {
    Changes changes;
    if (program.empty()) return changes;
    // Reads see earlier assignments in this action, while the caller retains
    // the original values until the whole action succeeds.
    std::unordered_map<Id,size_t> pending;
    auto read=[&](Id field) {
        if (field>=values.size()) throw Invalid{};
        auto it=pending.find(field);
        return it==pending.end()?values[field]:changes.writes[it->second].value;
    };
    try {
        for (const auto &[field,expression]:program) {
            if (field>=values.size()) throw Invalid{};
            float next=std::visit([&](const auto &v)->float {
                using T=std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T,float>) return v;
                if constexpr (std::is_same_v<T,Aspect>) return v.coefficient*aspect;
                if constexpr (std::is_same_v<T,Copy>) {
                    if (v.high<v.low) throw Invalid{};
                    const float source=read(v.source);
                    // A plain assignment preserves the bit pattern of -0.f.
                    const float value=v.gain==1 && v.offset==0?source:source*v.gain+v.offset;
                    return std::clamp(value,v.low,v.high);
                }
                if constexpr (std::is_same_v<T,Cycle>) {
                    if (!v.count) throw Invalid{};
                    return std::fmod(read(field)+1.f,float(v.count));
                }
                if constexpr (std::is_same_v<T,Wheel>) {
                    const float source=read(v.source),radius=read(v.radius),center=read(v.center);
                    if (v.inverse && !radius) throw Invalid{};
                    return v.inverse?(source-center)/radius:source*radius+center;
                }
            },expression);
            if (!std::isfinite(next)) throw Invalid{};
            auto [it,added]=pending.try_emplace(field,changes.writes.size());
            if (added) changes.writes.push_back({field,next});
            else changes.writes[it->second].value=next;
        }
    } catch (Invalid) {return {false,{}};}
    std::erase_if(changes.writes,[&](const Change &c) {
        return std::bit_cast<Id>(values[c.field])==std::bit_cast<Id>(c.value);
    });
    return changes;
}

Controller::Controller(Definition d):model(std::move(d)),held(model.bindings.size()),
    page(model.firstPage),pad(model.padStart) {}

void Controller::hide(Focus &focus) noexcept {
    if (focus.owner==model.owner) focus.owner=0;
    open=usingPad=false;
    drag=none;
}

Result Controller::update(const Input &input,Focus &focus,std::span<const float> values) {
    const Geometry geometry(model,input.viewport);
    const bool active=model.owner && input.active && input.focused &&
        usable({0,0,input.viewport.x,input.viewport.y}) && usable(geometry.canvas);
    if (!active || !open || focus.owner!=model.owner) hide(focus);
    const bool wasOpen=open;
    Point cursor=input.cursor;
    if (input.cursorUnit==Unit::Normalized) {
        cursor.x*=input.viewport.x;cursor.y*=input.viewport.y;
    }
    if (cursor.x!=lastCursor.x || cursor.y!=lastCursor.y) usingPad=false;
    lastCursor=cursor;
    auto visible=[&](const Control &c){return c.visible && (c.page==none || c.page==page);};
    auto hit=[&](Point p) {
        for (size_t i=model.controls.size();i>0;--i) {
            const auto &c=model.controls[i-1];
            if (!visible(c) || (!c.slider && !c.pad && c.primary==none && c.secondary==none)) continue;
            if (contains(geometry.pixels(c.area),p)) return c.enabled?Id(i-1):none;
        }
        return none;
    };
    std::vector<Assignment> edits;
    std::vector<Id> commands;
    Id nextPage=none;
    bool dismiss=false,valid=true,cancelDrag=false;
    auto slide=[&](const Control &c,Point pos) {
        const auto r=geometry.pixels(c.area);
        const auto &s=*c.slider;
        if (!usable(r) || !(s.inset>=0 && s.inset<.5f)) {valid=false;return;}
        const float t=unit((pos.x-r.x)/r.width);
        const float fraction=t*(1-2*s.inset)+s.inset;
        edits.push_back({s.field,s.origin+fraction*s.length});
        if (s.yField!=none) edits.push_back({s.yField,s.y});
    };
    auto apply=[&](Id action) {
        if (action==none) return;
        if (action>=model.actions.size()) {valid=false;return;}
        const auto &a=model.actions[action];
        edits.insert(edits.end(),a.fields.begin(),a.fields.end());
        if (a.command!=none) commands.push_back(a.command);
        if (a.page!=none) nextPage=a.page;
        dismiss|=a.close;
    };
    auto activate=[&](bool padInput,bool secondary,bool hold) {
        usingPad=padInput;
        // A reset or pad action must not be overwritten by a held mouse.
        if (padInput || secondary) cancelDrag=true;
        const Point point=padInput?geometry.pointer(pad):cursor;
        const auto index=hit(point);
        if (index==none) return;
        const auto &c=model.controls[index];
        if (c.pad && !secondary) {
            if (!padInput) drag=index;
            return;
        }
        if (c.slider && !secondary) {
            if (padInput) slide(c,point);
            else drag=index;
        }
        if (hold) return;
        apply(secondary?c.secondary:c.primary);
    };
    const auto launcher=[&] {
        return active && !open && input.character && model.opener && model.opener->visible &&
               (!focus.owner || focus.owner==model.owner);
    };
    bool down=false;
    for (size_t i=0;i<held.size();++i) {
        const auto &b=model.bindings[i];
        const bool pressed=input.focused && input.pressed && std::any_of(b.chords.begin(),b.chords.end(),
            [&](const std::string &chord){return input.pressed(chord);});
        const bool edge=pressed && !held[i];
        held[i]=pressed;
        // Consume inactive edges too. An opening click never reaches a
        // newly exposed button or starts a drag underneath the launcher.
        if (!pressed || !b.enabled(active,wasOpen && open,input.character)) continue;
        if (b.event==Event::Hold || b.event==Event::Primary) down=true;
        if (!edge) continue;
        switch (b.event) {
        case Event::OpenAt:
            if (!launcher() || !model.opener->enabled || !contains(geometry.pixels(model.opener->area),cursor)) break;
            [[fallthrough]];
        case Event::Toggle:
            if (focus.toggled==input.frame || (focus.owner && focus.owner!=model.owner)) break;
            focus.toggled=input.frame;
            if (open) hide(focus);
            else {open=true;focus.owner=model.owner;}
            break;
        case Event::Shortcut:
            focus.owner=model.owner;open=true;drag=none;
            if (b.page!=none) page=b.page;
            break;
        case Event::Close: hide(focus);break;
        case Event::Move:
            if (!open) break;
            usingPad=cancelDrag=true;
            pad.x=std::clamp(pad.x+b.step.x,model.padMin.x,std::max(model.padMin.x,model.padMax.x));
            pad.y=std::clamp(pad.y+b.step.y,model.padMin.y,std::max(model.padMin.y,model.padMax.y));
            break;
        default:
            if (open && wasOpen) activate(b.event==Event::Accept || b.event==Event::Alternate,
                b.event==Event::Secondary || b.event==Event::Alternate,b.event==Event::Hold);
            break;
        }
    }
    Result result;
    if (!open || !down || cancelDrag || dismiss || (nextPage!=none && nextPage!=page)) drag=none;
    if (drag!=none) {
        const auto &c=model.controls[drag];
        if (!c.pad) slide(c,cursor);
        else {
            const auto r=geometry.pixels(c.area);
            if (!usable(r)) valid=false;
            else {
                // Do not clamp axes independently. A wheel needs the original
                // direction even when the pointer is outside the rectangle.
                edits.push_back({c.pad->x,(cursor.x-r.x)/r.width});
                edits.push_back({c.pad->y,(cursor.y-r.y)/r.height});
                edits.push_back({c.pad->held,1.f});
                result.heldField=c.pad->held;
                apply(c.primary);
            }
        }
    }
    result.changes=valid?evaluate(edits,values,model.aspect):Changes{false,{}};
    if (result.changes.valid && !commands.empty()) {
        result.changes.valid=input.commit && input.commit(result.changes,commands);
        // The caller has committed the writes and refreshed the values.
        result.changes.writes.clear();
    }
    if (!result.changes.valid) drag=none;
    else {
        if (nextPage!=none && nextPage!=page) {page=nextPage;drag=none;}
        if (dismiss) hide(focus);
    }
    result.open=open;result.page=page;result.pad=pad;
    const auto render=[&](const Control &c,bool highlighted,bool dragging) {
        const auto r=geometry.pixels(c.area);
        if (!usable(r)) return;
        Item item{c.id,c.image,r,scaled(r,{1/input.viewport.x,1/input.viewport.y}),
                  c.enabled,highlighted,dragging,{}};
        if (c.slider && c.slider->field<values.size() && c.slider->length) {
            const auto &s=*c.slider;
            float x=values[s.field];
            for (const auto &v:result.changes.writes) if (v.field==s.field) x=v.value;
            if (s.inset<.5f) item.fraction=unit(((x-s.origin)/s.length-s.inset)/(1-2*s.inset));
        }
        if (highlighted) result.hot=c.id;
        result.items.push_back(item);
    };
    if (open) {
        const auto hot=hit(usingPad?geometry.pointer(pad):cursor);
        for (size_t i=0;i<model.controls.size();++i)
            if (visible(model.controls[i])) render(model.controls[i],i==hot,i==drag);
    } else if (launcher()) {
        render(*model.opener,model.opener->enabled && contains(geometry.pixels(model.opener->area),cursor),false);
    }
    return result;
}
}
