#include "machine.h"
#include <algorithm>
#include <cstring>

namespace ef::script {
// EFMI's text ABI supplies one line record per group of up to 64
// characters. Expand each group into instanced quads, avoiding a geometry
// shader feature requirement and depth clipping of packed D3D coordinates.
void Machine::draw_text(u32 count,u32 start) {
    const auto layout=view(program.intern("gs-t112")).read();
    const auto text=view(program.intern("gs-t113")).read();
    const auto params=view(program.intern("gs-t114")).read();
    if (layout.size()<32 || text.empty() || params.size()<18*4 || !slots.ps[100].data) return;
    struct Line { u32 first,length;float x,y; };
    auto line=[&](size_t i){Line result;memcpy(&result,layout.data()+i*sizeof(Line),sizeof(Line));return result;};
    const auto size=line(0);
    float p[18];
    memcpy(p,params.data(),sizeof(p));
    auto x=p[0],y=p[1],z=p[2],w=p[3];
    const float scale=p[17]*std::max(1.f,cs.params[3]/120.f);
    if (!(cs.params[0]>0 && cs.params[1]>0 && scale>0)) return;
    const float cx=(x+z)/2,cy=(y+w)/2;
    if (p[14]==1) z=x+size.x;
    else if (p[14]==2) {x=cx-size.x/2;z=cx+size.x/2;}
    else if (p[14]==3) x=z-size.x;
    if (p[15]==1) w=y+size.y;
    else if (p[15]==2) {y=cy-size.y/2;w=cy+size.y/2;}
    else if (p[15]==3) y=w-size.y;
    const auto shift=((z-x)-(p[2]-p[0]))*p[16]/2;
    const auto end=std::min<size_t>(layout.size()/sizeof(Line),size_t(start)+count);
    for (size_t i=std::max(1u,start);i<end && menu.size()<4096;++i) {
        const auto row=line(i);
        if (!row.length || row.first>=text.size()) break;
        const auto n=std::min<size_t>({64,row.length,text.size()-row.first});
        auto &item=menu.emplace_back();
        item.vertex=drawing->vertex;item.pixel=drawing->pixel;
        item.image=slots.ps[100].record();item.count=4;item.textInstances=u32(n+1);
        auto &v=item.params;
        std::copy_n(p+4,8,v.begin());
        v[8]=x-p[12];v[9]=y+p[13];v[10]=z+p[12];v[11]=w-p[13];
        v[12]=x+row.x+shift;v[13]=y+row.y;
        v[14]=2*scale/cs.params[0];v[15]=2*scale/cs.params[1];
        v[16]=float(i==1 && start==0);
        for (size_t j=0;j<n;++j) v[20+j]=text[row.first+j];
    }
}
void Machine::present_frame(const Frame &f) {
    frameScale=frame.time>0 && f.time>frame.time?(f.time-frame.time)*120.f:1.f;
    frame=f;
    menu.clear();
    snapshots.clear();
    input=nullptr; out=nullptr;
    // Culling a UID label can remove the draw that normally closes its
    // legacy group. Keep the nickname rule for this frame, then expire
    // only the verified group's flag before the next screen can reuse it.
    if (hiddenUidThisFrame) {
        for (auto [id,field]:program.legacyUidFlags)
            if ((hiddenUidThisFrame&field) && program.symbols[id].val==1) set(id,0);
        hiddenUidThisFrame=0;
    }
    ++frameNo;
    serial=0;
    slots={};
    targets={};
    auto invoke=[&](Id id) {
        budget=500000;
        try {run(id);} catch(const Fault &e){record_fault(e.what);}
    };
    for (auto id:program.present) invoke(id);
    for (auto &key:program.keys) {
        bool pressed=false;
        if (f.pressed) for (auto &chord:key.chords) if (f.pressed(chord)) {pressed=true;break;}
        if (key.pressed==pressed) continue;
        key.pressed=pressed;
        try {
            if (pressed && key.condition && !eval(key.condition)) continue;
            if (pressed) ++program.stats.keyActivations;
            if (!pressed && !key.hold) {
                if (key.on && !key.toggle) { invoke(key.up);key.on=false; }
                continue;
            }
            if ((!pressed && key.hold) || (pressed && key.toggle && key.on)) {
                if (key.on) {
                    for (size_t j=0;j<key.saved.size();++j) set(key.options[j].first,key.saved[j]);
                    key.on=false;invoke(key.up);
                }
                continue;
            }
            key.on=true;
            key.saved.clear();
            size_t next=0;
            for (auto &[sym,values]:key.options) {
                auto old=read(sym);
                if (key.saved.empty()) for (size_t j=0;j<values.size();++j)
                    if (eval(values[j])==old) { next=(j+1)%values.size();break; }
                key.saved.push_back(old);
                if (!values.empty()) set(sym,eval(values[next%values.size()]));
            }
            invoke(key.down);
        } catch(const Fault &e) {record_fault(e.what);}
    }
    if (!program.menus.empty()) update_menus();
    for(auto id:program.post) invoke(id);
}
} // namespace ef::script
