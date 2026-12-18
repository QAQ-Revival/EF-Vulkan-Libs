#include "palette.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace ef::menu {
namespace {
constexpr auto tau=2*std::numbers::pi_v<float>;
float unit(float x) {return std::clamp(x,0.f,1.f);}
}

Rect palette_layout(Rect main,float aspect) {
    if (!(aspect>0 && main.width>0 && main.height>0)) return {};
    Rect r{};
    r.width=main.width*(main.height*aspect<main.width?.16f:.5f);
    r.height=r.width*468.f/362.f/aspect;
    r.x=main.x-r.width+main.width*.01f;
    if (r.x<.01f) r.x=main.x+main.width*.99f;
    r.x=std::min(r.x,.99f-r.width);
    r.y=std::min(main.y+main.height*.035f,.98f-r.height-r.width*.27f/aspect);
    return r;
}

bool Palette::valid() const {
    for (const auto x:{area.x,area.y,area.width,area.height,aspect,hue,saturation,value,glow})
        if (!std::isfinite(x)) return false;
    return area.width>0 && area.height>0 && aspect>0 && count>=0 && count<=4;
}

int Palette::edit(Point cursor,bool clicked,bool held) {
    const auto [x,y,w,h]=area;
    if (!valid() || !std::isfinite(cursor.x) || !std::isfinite(cursor.y)) {drag=0;return -1;}
    const auto u=(cursor.x-x)/w,v=(cursor.y-y)/h;
    const auto dx=(cursor.x-(x+w*.434f))/aspect,dy=cursor.y-(y+h*.412f);
    const auto radius=std::sqrt(dx*dx+dy*dy);
    const bool right=u>.727f && u<.960f;
    if (clicked) {
        drag=0;
        if (right && v>.249f && v<.430f && (hasV || hasG)) {mode=!mode;return -1;}
        if (u>.153f && u<.314f && v>.557f && v<.681f) return 1;
        if (right && v>.493f && v<.673f) return 2;
        if (right && v>.733f && v<.913f) return 5;
        if (hasG && u>.218f && u<.665f && v>.805f && v<.885f) drag=2;
        else if (showTargets && u>=0 && u<1 && cursor.y>=y+h+w*.04f/aspect && cursor.y<=y+h+w*.27f/aspect) {
            const auto index=int(4*u);
            if (index<count) {selected=index;return 3;}
        } else if (radius<=h*.1763f) drag=1;
    }
    if (!held) drag=0;
    if (drag==2 && hasG) {glow=unit((u-.238f)/.407f);return 0;}
    if (drag!=1) return -1;
    if (radius>1e-6f) {
        hue=std::atan2(dy,dx)/tau;
        if (hue<0) hue+=1;
    }
    const auto r=unit(radius/(h*.1763f));
    if (!mode && hasS) saturation=r;
    else if (mode && hasV) value=r;
    else if (mode && hasG) glow=r;
    return 0;
}

Point Palette::marker() const {
    const auto [x,y,w,h]=area;
    const float r=h*.1763f*unit(!mode && hasS?saturation:mode && hasV?value:mode && hasG?glow:.9f);
    return {x+w*.434f+std::cos(hue*tau)*r*aspect,y+h*.412f+std::sin(hue*tau)*r};
}

std::vector<PaletteItem> Palette::items() const {
    using enum PaletteIcon;
    std::vector<PaletteItem> out;
    if (!valid()) return out;
    out.reserve(18);
    const auto [x,y,w,h]=area;
    const auto add=[&](PaletteIcon icon,float left,float top,float width,float height) {
        out.push_back({icon,{x+w*left,y+h*top,w*width,h*height}});
    };
    add(Panel,0,0,1,1);
    out.push_back({mode?Dark:Colour,{x+w*.434f-h*.1763f*aspect,y+h*.2357f,h*.3526f*aspect,h*.3526f}});
    const auto pos=marker();
    out.push_back({Marker,{pos.x-w*.0313f,pos.y-w*.0313f/aspect,w*.0626f,w*.0626f/aspect}});
    add(Reset,.153f,.557f,.1603f,.1237f);
    if (hasV || hasG) add(Mode,.727f,.249f,.2325f,.1795f);
    add(Random,.727f,.493f,.2325f,.1795f);
    add(Clear,.727f,.733f,.2325f,.1795f);
    if (hasG) {
        add(Track,.238f,.8436f,.407f,.0129f);
        add(Slider,.222f+.407f*unit(glow),.818f,.032f,.064f);
    }
    for (int i=0;showTargets && i<count;++i) {
        const float x0=x+w*i*.25f;
        Rect box{x0,y+h+w*.04f/aspect,w*.23f,w*.23f/aspect};
        out.push_back({Button,box});
        out.push_back({PaletteIcon(unsigned(Target0)+i),{x0+w*.012f,y+h+w*.052f/aspect,w*.206f,w*.206f/aspect}});
        if (selected==i) out.push_back({Selected,box});
    }
    return out;
}
} // namespace ef::menu
