#include "efmi/small_kernels.h"
#include <cstring>
#include <iostream>
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)

namespace {
using namespace ef;
View buffer(size_t n) {
    View v{std::make_shared<Data>()};
    v.data->bytes=std::make_shared<Bytes>(n);
    v.data->stride=16;
    return v;
}
void write(View &v,size_t i,auto value) {
    std::memcpy(v.data->bytes->data()+i*sizeof(value),&value,sizeof(value));
}
float read(const View &v,size_t i) {
    float result;
    std::memcpy(&result,v.read().data()+i*4,4);
    return result;
}
}

int main() {
    using namespace ef;
    Compute cs;
    cs.params={2,3,3,2,9,0.5f};
    cs.groups={1,1,1};
    auto &map=cs.inputs[1],&dst=cs.uav[0],&cfg=cs.cb[0];
    map=buffer(32);map.data->format="r32_float";map.data->stride=4;
    float table[]={2,0.25f,0,0.75f, 0,0,1,0};
    std::memcpy(map.data->bytes->data(),table,sizeof(table));
    cfg=buffer(256);
    write(cfg,20,1536u);write(cfg,21,1545u);
    auto source=buffer(1557*16);
    for (unsigned bone=0;bone<6;++bone) for (unsigned k=0;k<12;++k)
        write(source,1539*4+bone*12+k,float(100*bone+k));
    cs.inputs[0]=buffer(0);
    cs.inputs[0].length=source.size();
    cs.inputs[0].data->mapped=[&]{return source.read();};
    dst=buffer(24*16);
    dst.data->zeroFrom=0;
    const auto recorded=dst.record();
    auto run=[&]{return run_small(SmallKernel::WeightedBones,cs);};
    CHECK(run() && dst.data->zeroFrom==21*16);
    for (unsigned side=0;side<2;++side) for (unsigned k=0;k<12;++k) {
        const auto start=(3+side*9)*4;
        const float scale=k%4==3?0.5f:1.f;
        CHECK(read(dst,start+k)==(300*side+100+k)*scale);
        CHECK(read(dst,start+12+k)==0 && read(recorded,start+k)==0);
        CHECK(read(dst,start+24+k)==(300*side+150+k)*scale);
    }
    // Current-only, history-only and neither. Unwritten matrices survive.
    cs.params[5]=0;
    write(cfg,21,0u);
    CHECK(run() && read(dst,12)==200 && read(dst,48)==400);
    write(cfg,20,0u);write(cfg,21,1536u);
    CHECK(run() && read(dst,12)==200 && read(dst,48)==200);
    write(cfg,21,0u);
    auto rev=dst.data->revision;
    CHECK(run() && dst.data->revision==rev);
    // A truncated second pose must not leave the first pose half-applied.
    write(cfg,20,1536u);write(cfg,21,1546u);
    CHECK(!run() && dst.data->revision==rev);
    write(cfg,21,1545u);
    write(map,4,2.f);
    CHECK(!run() && dst.data->revision==rev);
    write(map,4,0.f);
    cs.params[4]=6;
    CHECK(!run() && dst.data->revision==rev);
}
