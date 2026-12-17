#pragma once
#include "compute/kernels.h"
#include <cstring>
#include <fstream>

namespace dispatch_fixture {
inline bool signed_loads(ef::Kernels &kernels) {
    using namespace ef;
    const auto path=std::filesystem::absolute("gpu-case/signed.hlsl");
    std::ofstream(path)<<R"(
        Texture2D<int> tex : register(t0);
        Buffer<int> values : register(t1);
        Texture2D<int> empty : register(t2);
        RWStructuredBuffer<int4> result : register(u0);
        [numthreads(1,1,1)] void main() {
            result[0]=int4(tex.Load(int3(0,0,0)),tex.Load(int3(1,0,0)),values[0],empty.Load(int3(0,0,0)));
        }
    )";
    Compute cs{};
    cs.groups={1,1,1};
    auto &image=cs.inputs[0].data;
    image=std::make_shared<Data>();
    image->file=path.parent_path()/"signed.dds";image->image=true;
    u32 dds[39]{};
    dds[0]=0x20534444;dds[1]=124;dds[3]=1;dds[4]=2;dds[7]=1;dds[19]=32;
    dds[21]=0x30315844;dds[32]=43;dds[33]=3;dds[35]=1;
    dds[37]=u32(-654321);dds[38]=123;
    std::ofstream(image->file,std::ios::binary).write(reinterpret_cast<char *>(dds),sizeof(dds));
    auto &input=cs.inputs[1].data;
    input=std::make_shared<Data>();input->format="r32_uint";input->stride=4;
    input->bytes=std::make_shared<Bytes>(4);
    const int expected[]{-654321,123,-87,0};
    std::memcpy(input->bytes->data(),expected+2,4);
    auto &out=cs.uav[0];
    out.data=std::make_shared<Data>();out.data->stride=16;
    out.data->bytes=std::make_shared<Bytes>(16);
    if (!kernels.execute(path,cs) || out.read().size()!=16 || std::memcmp(out.read().data(),expected,16))
        return false;
    image=std::make_shared<Data>();
    image->file=path.parent_path()/"glow.dds";image->image=true;
    return !kernels.execute(path,cs);
}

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
