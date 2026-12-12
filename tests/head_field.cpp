#include "efmi/small_kernels.h"
#include <cstring>
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr<<"Line "<<__LINE__<<": " #x "\n";return 1; } } while (0)

namespace {
ef::View buffer(size_t count,ef::u32 stride) {
    ef::View v{std::make_shared<ef::Data>()};
    v.data->bytes=std::make_shared<ef::Bytes>(count*stride);
    v.data->stride=stride;
    return v;
}
using Point=std::array<float,4>;
void put(ef::View &v,size_t i,Point p) {std::memcpy(v.write().data()+i*v.data->stride,p.data(),16);}
Point get(const ef::View &v,size_t i) {
    Point p;
    std::memcpy(p.data(),v.read().data()+i*v.data->stride,16);
    return p;
}
}

int main() {
    using enum ef::SmallKernel;
    for (auto kernel:{Head16,Head40,HeadHigh16,HeadHigh40}) {
        ef::Compute cs;
        bool high=kernel==HeadHigh16 || kernel==HeadHigh40;
        unsigned stride=kernel==Head16 || kernel==HeadHigh16?16:40;
        cs.groups={1,1,1};
        cs.cb[0]=buffer(16,16);
        auto &grid=cs.inputs[high?114:2];
        grid=buffer(12,16);
        put(grid,0,{0,0,0,2});put(grid,1,{1,1,1,2});put(grid,2,{1,1,1,0});
        for (unsigned i=0;i<8;++i) put(grid,4+i,{float(i&1),float((i>>1)&1),float(i>>2),0});
        auto p=cs.params.data()+(high?980:0);
        p[0]=2;p[high?2:1]=.5f;p[high?4:2]=1;p[high?5:3]=1;
        cs.inputs[0]=buffer(4,16);
        auto &bones=cs.inputs[0];
        // Rotation around Z with translation (2,1,0) after removing scale.
        put(bones,1,{0,-2,0,4});put(bones,2,{2,0,0,2});put(bones,3,{0,0,2,0});
        auto &v=cs.uav[5];
        v=buffer(65,stride);
        std::fill(v.data->bytes->begin(),v.data->bytes->end(),0x55);
        put(v,0,{1.5f,1.25f,.75f,33});put(v,1,{1,1,-.1f,42});put(v,64,{2,2,2,1});
        const auto before=v.record();
        CHECK(ef::run_small(kernel,cs));
        CHECK((get(v,0)==Point{1.25f,1.375f,1.125f,33}));
        CHECK((get(before,0)==Point{1.5f,1.25f,.75f,33}));
        CHECK(get(v,1)==get(before,1) && get(v,64)==get(before,64));
        for (size_t i=0;i<65;++i)
            CHECK(!std::memcmp(v.read().data()+i*stride+12,before.read().data()+i*stride+12,stride-12));
        auto saved=*v.data->bytes;
        p[high?5:3]=0;
        CHECK(ef::run_small(kernel,cs) && *v.data->bytes==saved);
        ef::u32 flags=33;
        std::memcpy(cs.cb[0].write().data()+76,&flags,4);
        put(v,0,{.5f,2,.25f,7});
        CHECK(ef::run_small(kernel,cs));
        CHECK((get(v,0)==Point{.75f,2.5f,.375f,7}));
        saved=*v.data->bytes;
        grid.length=16*11;
        CHECK(!ef::run_small(kernel,cs) && *v.data->bytes==saved);
        grid.length=0;
        cs.groups[0]=100;
        v=buffer(4097,stride);
        CHECK(!ef::run_small(kernel,cs));
    }
}
