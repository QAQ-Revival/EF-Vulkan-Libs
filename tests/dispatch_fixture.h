#pragma once
#include "compute/kernels.h"
#include <cstring>
#include <fstream>

namespace dispatch_fixture {
inline bool verify(ef::Kernels &kernels) {
    using namespace ef;
    const auto path=std::filesystem::absolute("gpu-case/working_set.hlsl");
    std::ofstream(path)<<R"(
        Texture1D<float4> IniParams : register(t120);
        RWStructuredBuffer<float4> vertices : register(u2);
        [numthreads(1,1,1)] void main() { vertices[0].x+=IniParams[245].z; }
    )";
    Compute cs{};
    cs.groups={1,1,1};
    auto &out=cs.uav[2];
    out.data=std::make_shared<Data>();
    out.data->stride=16;
    out.data->bytes=std::make_shared<Bytes>(16);
    kernels.take_stats();
    for (unsigned pass=0;pass<3;++pass) {
        cs.params[245*4+2]=pass==2?2.f:1.f;
        for (unsigned i=0;i<13;++i) {
            cs.params[0]=float(pass*13+i);
            float v[]{float(i),3.f,4.f,5.f};
            std::memcpy(out.write().data(),v,sizeof(v));
            if (!kernels.execute(path,cs)) return false;
            v[0]+=cs.params[245*4+2];
            if (std::memcmp(out.read().data(),v,sizeof(v))) return false;
        }
        const auto stats=kernels.take_stats();
        if (stats.comparisons!=13 || stats.replays!=(pass==1?13:0) ||
            stats.dispatches!=(pass==1?0:13)) return false;
    }
    return true;
}
}
