#include "text_layout.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ef {
GlyphWidths glyph_widths(const unsigned char *rgba,u32 red) {
    GlyphWidths widths{};
    for (u32 c=0;c<widths.size();++c) {
        const u32 x=240+c%16,y=76+2*(c/16);
        widths[c]=rgba[4*(y*256+x)+red];
    }
    return widths;
}

namespace {
struct Row {
    u32 first,count;
    float x,y;
};
static_assert(sizeof(Row)==16);
}

bool layout_text(Compute &cs,const GlyphWidths &widths) {
    const auto &out=cs.uav[0],&text=cs.inputs[113],&settings=cs.inputs[114];
    if (cs.groups!=std::array<u32,3>{1,1,1} || !out.data || out.data->mapped || out.data->image ||
        out.data->stride!=16 || !text.data || text.data->format!="r8_uint" || text.data->mapped ||
        !settings.data || settings.data->mapped || settings.data->stride!=72 ||
        text.data==out.data || settings.data==out.data) return false;
    const auto source=text.read(),params=settings.read();
    const auto capacity=out.read().size()/sizeof(Row);
    if (params.size()<72 || capacity<2 || source.empty() || !source[0]) return false;
    const auto end=std::find(source.begin(),source.end(),0);
    if (end==source.end() || end-source.begin()>65535) return false;

    float p[18];
    std::memcpy(p,params.data(),sizeof(p));
    const auto w=cs.params[0],h=cs.params[1],scale=p[17],rect=p[2]-p[0];
    if (!(w>0 && h>0 && scale>0 && rect>0) || !std::isfinite(w+h+scale+rect+cs.params[3])) return false;
    const float dpi=std::max(1.f,cs.params[3]/120.f);
    const float lineHeight=16.f/h*2.f*scale*dpi;
    float x=0,y=0,maxWidth=0,atSpace=0;
    u32 space=UINT32_MAX;
    std::vector<Row> rows{{0,0,0,0}};
    size_t line=0;
    auto align=[&](float width) {
        maxWidth=std::max(maxWidth,width);
        const float delta=p[16]==1?(rect-width)/2:p[16]==2?rect-width:0;
        if (delta) for (size_t i=line;i<rows.size();++i) rows[i].x+=delta;
    };
    // Keep text runs of at most 64 characters. A run boundary does not
    // move the baseline. Alignment applies to all runs of a visual line.
    u32 i=0;
    while (source[i]) {
        const auto c=source[i];
        if (c>=127 || (c<32 && c!='\n' && c!='\r')) return false;
        if (c==' ') {space=i;atSpace=x;}
        x+=float(widths[c])/w*2.f*scale*dpi;
        if (c=='\n' || x>=rect) {
            if (c!='\n' && space!=UINT32_MAX) {
                // A previous run may own the last space. The legacy GPU
                // program can rewind across it. Leave that case unchanged.
                if (space<rows.back().first) return false;
                rows.back().count=space-rows.back().first;
                i=space;
                x=atSpace;
            } else rows.back().count=i-rows.back().first+1;
            align(x);
            x=0;y-=lineHeight;space=UINT32_MAX;
            line=rows.size();
        } else if (i-rows.back().first>=63) rows.back().count=64;
        else {++i;continue;}
        if (rows.size()+1>=capacity) return false;
        rows.push_back({++i,0,x,y});
    }
    rows.back().count=i-rows.back().first+1;
    if (source[i-1]!='\n' && source[i-1]!='\r') {
        align(x);
        y-=lineHeight;
    } else maxWidth=std::max(maxWidth,x);
    if (!std::isfinite(maxWidth) || !std::isfinite(y)) return false;

    // Commit only once the entire layout fits. Header words and unused
    // rows retain their original values, just as for a partial UAV write.
    auto dst=out.write();
    const float extent[]={maxWidth,y};
    std::memcpy(dst.data()+8,extent,sizeof(extent));
    std::memcpy(dst.data()+16,rows.data(),rows.size()*sizeof(Row));
    return true;
}
} // namespace ef
