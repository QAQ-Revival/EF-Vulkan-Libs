#include "efmi/text_layout.h"
#include <algorithm>
#include <cstring>
#include <iostream>

using namespace ef;
namespace {
#define CHECK(expr) do { if (!(expr)) {std::cerr<<"line "<<__LINE__<<" "<<#expr<<"\n";return 1;} } while(0)
View buffer(size_t size,u32 stride) {
    View v{std::make_shared<Data>()};
    v.data->bytes=std::make_shared<Bytes>(size);
    v.data->stride=stride;
    return v;
}
}

int main() {
    Bytes atlas(256*96*4);
    atlas[4*(256*84+241)+2]=9; // A
    auto widths=glyph_widths(atlas.data(),2);
    CHECK(widths[65]==9 && !glyph_widths(atlas.data(),0)[65]);
    widths.fill(8);widths[10]=widths[13]=0;
    Compute c;
    c.groups={1,1,1};
    c.params[0]=128;c.params[1]=64;c.params[3]=120;
    auto &out=c.uav[0];
    out=buffer(256,16);
    std::ranges::fill(out.write(),0xab);
    auto &args=c.inputs[114];
    args=buffer(72,72);
    auto set=[&](std::string s,float extent,float align) {
        auto &v=c.inputs[113];
        v=buffer(s.size()+1,1);
        v.data->format="r8_uint";
        std::memcpy(v.write().data(),s.data(),s.size());
        float p[18]{};
        p[2]=extent;p[16]=align;p[17]=1;
        std::memcpy(args.write().data(),p,sizeof(p));
    };
    struct Row { u32 start,n;float x,y; };
    auto row=[&](int i) {
        Row r;
        std::memcpy(&r,out.read().data()+i*16,16);
        return r;
    };
    set("AA AA",.5f,1);
    auto before=out.record();
    CHECK(layout_text(c,widths));
    CHECK(row(0).start==0xabababab && row(0).x==.25f && row(0).y==-1);
    CHECK(row(1).start==0 && row(1).n==2 && row(1).x==.125f);
    CHECK(row(2).start==3 && row(2).n==3 && row(2).y==-.5f);
    CHECK(row(3).start==0xabababab && before.read()[16]==0xab);
    set("A\nB\n",1,2);
    CHECK(layout_text(c,widths) && row(1).n==2 && row(1).x==.875f && row(0).y==-1);
    set(std::string(65,'x'),16,0);
    CHECK(layout_text(c,widths) && row(1).n==64 && row(2).start==64 && row(2).n==2 && row(2).x==8);
    set("abc",.25f,0);
    c.params[3]=240;
    CHECK(layout_text(c,widths) && row(0).y==-4 && row(3).n==1);
    const auto saved=*out.data->bytes;
    const auto revision=out.data->revision;
    out.length=32;
    CHECK(!layout_text(c,widths));
    out.length=0;
    set("A\x80",1,0);
    CHECK(!layout_text(c,widths));
    set("",1,0);
    CHECK(!layout_text(c,widths));
    set("A",1,0);
    c.inputs[113].length=1;
    CHECK(!layout_text(c,widths));
    CHECK(saved==*out.data->bytes && out.data->revision==revision);
    return 0;
}
