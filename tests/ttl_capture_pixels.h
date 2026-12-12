#pragma once
#include "ttl_images.h"
#include "vulkan/ttl/capture.h"

namespace ttl_test {
struct Vertex { float x,y,z,u,v,r,g; };
struct AlignedParams {
    ef::ttl::MaskParams value;
    unsigned char padding[240]{};
};
static_assert(sizeof(AlignedParams)==256);

// Four 4x2 captures sharing one layer. The fourth deliberately has no back face.
struct Data {
    AlignedParams params[4]{};
    Color mask[32+8+2]{};
    U indices[15]{0,0,0, 0,1,2, 3,5,4, 6,7,8, 9,10,11};
    Vertex mesh[4][13]{};
    static constexpr float backgroundZ[8]={0,.5f,.625f,.75f,.875f,.25f,.5f,0};
    static constexpr Color background{.125f,.25f,.375f,.625f};
    static constexpr float nearZ[4]={.75f,.75f,.75f,.5f};
    static constexpr float farZ[4]={.5f,.75f,.5f,0};
    static constexpr float uniform[4]={0,-1,.375f,.625f};
    Data() {
        params[0].value={-1,3,0,3};   // mip 0, A, default scalar
        params[1].value={.5f,1,1,3}; // mip 0, G, inverted four-tap seam
        params[2].value={1,0,0,3};    // mip 1, R, cutout at x=3
        params[3].value={1.5f,2,0,3}; // mip 2, B, saturation
        for (U y=0;y<4;++y) for (U x=0;x<8;++x)
            mask[y*8+x]={0,float(1+(x+2*y)%8)/8,0,(x+y)%2?.75f:.25f};
        for (U y=0;y<2;++y) for (U x=0;x<4;++x)
            mask[32+y*4+x]={float(1+2*x+y)/8,0,0,0};
        mask[40]={0,0,.25f,0};mask[41]={0,0,.75f,0};
        for (U test=0;test<4;++test) {
            const float scale=test<2?.5f:test==2?1.f:2.f;
            for (U i=0;i<3;++i) {
                float x=i==1?2.f:0.f,y=i==2?2.f:0.f;
                float u=x*scale-(test==1?.0625f:0.f),v=y*scale-(test==1?.125f:0.f);
                x=2*x-1;y=2*y-1;
                auto *triangle=mesh[test]+1+i; // A nonzero base and first index exercise both parameters.
                triangle[0]={x,y,nearZ[test],u,v,1,0};
                triangle[3]={x,y,farZ[test],u,v,0,1};
                // Farther same-facing triangle must not overwrite alpha.
                triangle[6]={x,y,.375f,u,v+.25f,1,1};
                // Equal-depth second fragment, rejected by the original native cutout.
                triangle[9]={x,y,nearZ[test],.875f,.125f,1,1};
            }
        }
    }

    static Upload scene() {
        Upload inputs;
        for (U i=0;i<pixels;++i) {
            inputs.rgba[0][i]={0,0,0,pack(i%4==3?.5f:1.f)};
            inputs.rgba[1][i]={0,0,0,pack(1.f)};
            inputs.z.back()[i]=backgroundZ[i];
            for (auto &frame:inputs.background) frame[i]=background;
        }
        return inputs;
    }

    static float expectedAlpha(U test,U x,U y) {
        if (test==0) return (x+y)%2?.75f:.25f;
        if (test==1) {
            float sum=0;
            for (U i:{x+7,x+8}) for (U j:{y+3,y+4}) sum+=float(1+(i+2*j)%8)/8;
            return .5f*(1-sum*.25f);
        }
        if (test==2) return x==3?0.f:float(1+2*x+y)/8;
        return x%2?1.f:.375f;
    }
    static void verify(const Images::Result &result,bool mask) {
        float worst=0;
        for (U t=0;t<4;++t) for (U p=0;p<pixels;++p) {
            Color expected=background;
            const float a=mask?expectedAlpha(t,p%4,p/4):
                t==2 && p%4==3?0.f:uniform[t]<0?1.f:uniform[t];
            auto mix=[&](U component,float z) {
                if (z<=0 || z<backgroundZ[p]) return;
                for (U k=0;k<3;++k) expected[k]=expected[k]*(1-a)+(k==component?a:0.f);
            };
            if (t==1) {mix(0,nearZ[t]);mix(1,farZ[t]);} // Equal Z retains front then back.
            else {mix(1,farZ[t]);mix(0,nearZ[t]);}
            CHECK(result[t][p][3]==background[3]);
            for (U k=0;k<3;++k) {
                const auto e=std::abs(result[t][p][k]-expected[k]);
                if (!(e<3e-6f)) {
                    std::cerr<<"test="<<t<<" pixel="<<p<<" channel="<<k<<" expected="<<expected[k]
                             <<" actual="<<result[t][p][k]<<'\n';
                    throw std::runtime_error("Capture mismatch");
                }
                worst=std::max(worst,e);
            }
        }
        std::cout<<"mask="<<mask<<" capturePixels=32 alphaPreserved=32 maxRGB="<<worst<<'\n';
    }
};
}
