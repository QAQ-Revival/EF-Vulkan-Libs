#pragma once
#include "replay_data.h"
#include "ttl_tile_images.h"

namespace ttl_test::batch {
// Both triangles cover the same ten pixel centres, entirely inside this box.
// Its padded archive starts at (2,2). Only the second layer stays at (0,0).
constexpr VkRect2D bounds{{3,3},{4,4}};
constexpr U probeStorage=1024; // Relative to the storage descriptor at 10 * 256.
constexpr U pixel(U x,U y) {return y*screen.width+x;}
static_assert(screen.width==8 && screen.height==8 && extent.width==4 && extent.height==2);

// This copy is consumed only by the original pipeline. Its index range,
// positions, UVs and packed bone indices all differ from the last replay.
struct ProbeMesh {
    Color positions[4]{};
    std::array<float,2> uv[4]{};
    U bones[4]{};
    std::uint16_t indices[3]={0,1,2};
};
constexpr VkDeviceSize probeBase=offsetof(ReplayData,params)+offsetof(ReplayData::Slice,pad);
static_assert(sizeof(ProbeMesh)<=sizeof(ReplayData::Slice::pad));

inline ReplayData geometry() {
    ReplayData data;
    ProbeMesh probe;
    for (U i=1;i<4;++i) {
        // The diagonal is at x+y=10.25, away from all pixel centres.
        const float u=(i==2?7.25f:3.f)/8, v=(i==3?7.25f:3.f)/8;
        data.packed[i]={2*u-1,2*v-1,.5f,u,v};
        data.positions[i]={0,2*u-1,2*v-1,.75f};
        data.uv[i]={u,v};
        // The 4x2 probe starts at x=1. Negative viewport height determines
        // which albedo texel supplies each row. The scissor excludes x=3.
        const float x=i==2?2.f:0.f, y=i==3?2.f:0.f;
        probe.positions[i]={0,2*x-.5f,2*y-1,.5f};
        probe.uv[i]={y*.5f,x};
        probe.bones[i]=3;
    }
    std::memcpy(data.params[0].pad,&probe,sizeof(probe));
    return data;
}

inline TileImages::Contents background() {
    TileImages::Contents seed;
    seed.depth[pixel(3,3)]=.25f;
    seed.depth[pixel(6,3)]=.5f;
    for (auto &frame:seed.backdrop) for (U i=0;i<areaPixels;++i) frame[i][3]=float(i+1)/128;
    return seed;
}

struct Change {U x,y;float r,g,b;};
constexpr Change changes[]={
    {3,3,.72705078125f,.375f,.75f}, {4,3,1.5f,0,0}, {5,3,1.5f,0,0}, {6,3,.546875f,.3125f,.375f},
    {3,4,.72705078125f,.375f,.75f}, {4,4,1.25f,.25f,.375f}, {5,4,1.3125f,.25f,.375f},
    {3,5,.67236328125f,.53125f,.9375f}, {3,6,.72705078125f,.375f,.75f}
};
inline TileImage expected(const TileImages::Contents &seed) {
    auto result=seed.backdrop[0];
    for (auto [x,y,r,g,b]:changes) {
        auto &p=result[pixel(x,y)];
        p={r,g,b,p[3]};
    }
    return result;
}
inline Frame probeExpected() {
    Frame result;
    result.fill(backdrop);
    result[1]=result[2]={.4072265625f,.314453125f,.375f,1};
    result[5]=result[6]={.3759765625f,.314453125f,.375f,1};
    return result;
}

// Independently reconstruct the table from the bound geometry, point-sampled
// fixture textures, reversed depth and straight-alpha layers.
inline void checkOracle() {
    const auto data=geometry();
    const auto seed=background();
    const auto ref=expected(seed);
    U drawn=0;
    const auto &a=data.packed[1],&b=data.packed[2],&c=data.packed[3];
    for (U y=0;y<8;++y) for (U x=0;x<8;++x) {
        const U i=pixel(x,y);
        auto value=seed.backdrop[0][i];
        const auto u=((float(x)+.5f)/4-1-a.x)/(b.x-a.x);
        const auto v=((float(y)+.5f)/4-1-a.y)/(c.y-a.y);
        if (u>=0 && v>=0 && u+v<1) {
            CHECK(x>=3 && y>=3 && x<7 && y<7);
            const U t=U((a.u+u*(b.u-a.u))*4);
            const float albedo=float(1+t)/32;
            if (seed.depth[i]<=a.z && t) {
                if (t==2) value={1,0,0,value[3]};
                else value={.421875f+albedo,.3125f,.375f,value[3]};
            }
            if (seed.depth[i]<=data.positions[1][3] && (t==1 || t==2)) {
                const Color nearColor=t==2?Color{2,0,0,1}:Color{.9072265625f+albedo,.4375f,1.125f,1};
                for (U k=0;k<3;++k) value[k]=.5f*(value[k]+nearColor[k]);
            }
        }
        CHECK(value==ref[i]);
        drawn+=value!=seed.backdrop[0][i];
    }
    CHECK(drawn==std::size(changes));
    ProbeMesh probe;
    std::memcpy(&probe,data.params[0].pad,sizeof(probe));
    const auto &adjust=data.params[1].value;
    const auto &tint=data.params[3].value;
    const U i0=1+probe.indices[0],i1=1+probe.indices[1],i2=1+probe.indices[2];
    const auto &p=probe.positions[i0],&right=probe.positions[i1],&bottom=probe.positions[i2];
    const auto &bone=data.params[10+probeStorage/256].value;
    const float red=tint[0]+adjust[0]+adjust[1]*probe.bones[i0]+bone[0]/1024;
    const float green=tint[1]*(2*adjust[2]+adjust[3]+bone[1]/1024)+.125f;
    const auto probeRef=probeExpected();
    for (U y=0;y<2;++y) for (U x=0;x<4;++x) {
        const float u=((float(x)+.5f)/2-1-p[1])/(right[1]-p[1]);
        const float v=(1-(float(y)+.5f)-p[2])/(bottom[2]-p[2]);
        auto value=backdrop;
        if (x<3 && u>=0 && v>=0 && u+v<1) {
            const U texel=U(v*probe.uv[i2][0]*4);
            value={red+float(texel+1)/32,green,tint[2]+.125f,1};
        }
        CHECK(value==probeRef[x+4*y]);
    }
    std::cout<<"batchOracle=ok changed="<<drawn<<" preserved="<<areaPixels-drawn<<'\n';
}

struct Readback {
    TileImages::Contents seed;
    TileImage output;
    std::array<Frame,2> probe;
    void read(const TileImages &tiles,const Images &game) {
        seed=tiles.seed;
        std::memcpy(&output,static_cast<const unsigned char *>(tiles.mapped)+sizeof(seed),sizeof(output));
        std::memcpy(&probe,static_cast<const unsigned char *>(game.mapped)+sizeof(Upload),sizeof(probe));
    }
};

inline void verify(const Readback &values) {
    const auto ref=expected(values.seed);
    U changed=0;
    float worst=0;
    for (U i=0;i<areaPixels;++i) {
        const auto &p=values.output[i],&bg=values.seed.backdrop[0][i];
        if (ref[i]==bg) CHECK(p==bg);
        else {
            ++changed;
            CHECK(p[3]==bg[3]);
            for (U c=0;c<3;++c) {
                const float error=std::abs(p[c]-ref[i][c]);
                if (!(error<=3e-6f)) {
                    std::cerr<<"batch pixel "<<i%8<<','<<i/8<<" component "<<c
                             <<" expected "<<ref[i][c]<<" got "<<p[c]<<'\n';
                    throw std::runtime_error("PreparedBatch blend mismatch");
                }
                worst=std::max(worst,error);
            }
        }
    }
    const auto &probe=values.probe;
    CHECK(probe[0]==probeExpected());
    CHECK(std::memcmp(&probe[0],&probe[1],sizeof(Frame))==0);
    std::cout<<"preparedPairs=2 archive=2,2 changed="<<changed<<" preserved="<<areaPixels-changed
             <<" alphaPreserved="<<areaPixels<<" worstRGB="<<worst<<" restoredDrawPixels="<<pixels<<'\n';
}
}
