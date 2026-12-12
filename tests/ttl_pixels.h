#pragma once
#include "ttl_device.h"
#include <array>
#include <bit>
#include <cmath>

namespace ttl_test {
constexpr VkExtent2D extent{4,2};
constexpr U pixels=extent.width*extent.height;
constexpr U pairs=4;
constexpr U faces=2*pairs;
using Color=std::array<float,4>;
using Half=std::array<std::uint16_t,4>;
using Frame=std::array<Color,pixels>;

// Fixture values are all zero or exactly representable positive normal halves.
inline std::uint16_t pack(float x) {
    if (x==0) return 0;
    auto bits=std::bit_cast<U>(x);
    CHECK(x>=0x1p-14f && x<=65504 && !(bits&8191u));
    return std::uint16_t((bits>>13)-(112u<<10));
}

struct Upload {
    std::array<std::array<Half,pixels>,faces> rgba{};
    std::array<std::array<float,pixels>,faces+1> z{};
    std::array<Frame,pairs> background{};
};
struct Fixture {
    Upload upload;
    std::array<std::array<Color,pixels>,faces> linear{};
    void put(U pixel,U face,float z,Color value) {
        linear[face][pixel]=value;
        upload.z[face][pixel]=z;
        for (U i=0;i<4;++i) upload.rgba[face][pixel][i]=pack(value[i]);
    }
    Fixture() {
        upload.z.back()={.25f,.75f,.5f,0,.5f,.25f,.25f,.25f};
        for (auto &frame:upload.background) {
            for (U i=0;i<pixels;++i) frame[i]={.125f,.25f,.375f,float(i+1)/16};
            frame[0]={0,1,0,.75f};
            frame[7][3]=.875f;
        }
        put(0,0,.75f,{1,0,0,.5f});
        put(0,1,.5f,{0,0,1,.25f});
        put(1,0,.5f,{0,0,1,1});          // Behind the scene.
        put(2,1,.5f,{0,1,0,.5f});        // Equal depth survives.
        put(3,0,0,{1,0,0,1});            // Clear depth even when scene is clear.
        put(3,1,.5f,{0,0,1,0});          // Masked out.
        put(4,0,.5f,{1,0,0,.5f});
        put(4,5,.5f,{0,0,1,.25f});       // Stable order across equal depths.
        put(5,2,.625f,{4,0,2,1.25f});    // Unclipped HDR and saturated opacity.
        put(6,7,.75f,{1,1,1,.5f});       // Only the last back face contributes.
        put(7,0,.625f,{1,0,0,.5f});
        put(7,1,.875f,{0,1,0,.25f});
        put(7,2,.5f,{0,0,1,.25f});
        put(7,3,.25f,{4,0,0,.5f});
        put(7,4,.5f,{1,0,1,.25f});
        put(7,5,.75f,{0,1,1,.25f});
        put(7,6,.375f,{2,2,0,.5f});
        put(7,7,.9375f,{3,0,0,.125f});
    }

    Color expected(U pixel,U n) const {
        std::array<U,faces> order{0,1,2,3,4,5,6,7};
        auto z=[&](U i) {return upload.z[i][pixel];};
        std::stable_sort(order.begin(),order.begin()+2*n,[&](U a,U b){return z(a)<z(b);});
        auto scene=upload.background[n-1][pixel];
        for (U j=0;j<2*n;++j) {
            auto i=order[j];
            if (z(i)<=0 || z(i)<z(faces)) continue;
            auto src=linear[i][pixel];
            auto alpha=std::clamp(src[3],0.f,1.f);
            for (U k=0;k<3;++k) scene[k]=src[k]*alpha+scene[k]*(1-alpha);
        }
        return scene;
    }

    void verify(const std::array<Frame,pairs> &results) const {
        float worst=0;
        for (U i=0;i<pairs;++i) for (U p=0;p<pixels;++p) {
            const auto dst=results[i][p],ref=expected(p,i+1);
            CHECK(dst[3]==upload.background[i][p][3]);
            for (U c=0;c<3;++c) {
                const float error=std::abs(dst[c]-ref[c]);
                if (!(error<3e-6f)) {
                    std::cerr<<"pairs="<<i+1<<" pixel="<<p<<" channel="<<c
                             <<" expected="<<ref[c]<<" got="<<dst[c]<<'\n';
                    throw std::runtime_error("unexpected blend");
                }
                worst=std::max(worst,error);
            }
        }
        std::cout<<"pixels="<<pixels*pairs<<" alphaPreserved="<<pixels*pairs<<" worstRGB="<<worst<<'\n';
    }
};
}
