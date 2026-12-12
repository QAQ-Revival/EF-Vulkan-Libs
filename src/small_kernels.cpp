#include "small_kernels.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ef {
// Only specialize the reviewed programs. Matching a filename is unsafe:
// two Mods can call different programs by the same name. Whitespace and
// line comments may differ. Any change in the computation uses Vulkan.
SmallKernel recognize_kernel(std::string_view s) {
    uint64_t h=14695981039346656037ull;
    for (size_t i=0;i<s.size();++i) {
        if (s[i]=='/' && i+1<s.size() && s[i+1]=='/') {
            auto end=s.find('\n',i);
            if (end==s.npos) break;
            i=end;continue;
        }
        if (s[i]==' ' || s[i]=='\t' || s[i]=='\r' || s[i]=='\n') continue;
        h=(h^static_cast<unsigned char>(s[i]))*1099511628211ull;
    }
    switch(h) {
    case 0xb65014fd016a80b2ull: return SmallKernel::Face;
    case 0x809c2fc0bdb071e4ull: return SmallKernel::Height;
    case 0x0ca8729f5e4fa4f3ull: return SmallKernel::HeightSelected;
    case 0x7aa8a69433208f91ull: return SmallKernel::HeightRows;
    case 0x6344b1cc401f9efdull: return SmallKernel::HeightRows245;
    case 0x94821f15e7a2015dull: return SmallKernel::Hide;
    case 0xaa6ef394125c1fc2ull: return SmallKernel::Owner;
    case 0x8b512770452e5e91ull: return SmallKernel::OwnerOffset;
    default:return SmallKernel::None;
    }
}
static u32 as_uint(float x) {
    return x>=0 && x<4294967296.f ? static_cast<u32>(x) : 0;
}
bool run_small(SmallKernel kernel,Compute &cs) {
    if (kernel==SmallKernel::None) return false;
    const bool owner=kernel==SmallKernel::Owner || kernel==SmallKernel::OwnerOffset;
    auto &output=cs.uav[owner?6:0];
    if (!output.data || output.data->mapped || output.read().empty()) return false;
    if (!cs.groups[0] || !cs.groups[1] || !cs.groups[2]) return true;
    auto *dst=output.data->bytes.data()+output.offset;
    auto size=output.size()/16;
    const auto *p=cs.params.data();
    if (kernel==SmallKernel::Hide) {
        auto row=size_t(as_uint(p[0]))*16;
        for (auto i:{0,1,2,6,7,8}) if (row+i<size) memset(dst+(row+i)*16,0,12);
    } else {
        auto cfg=cs.cb[0].read();
        if (cfg.size()<256) return false;
        if (owner || kernel==SmallKernel::Face) {
            auto bones=cs.inputs[0].read();
            const auto row=owner ? size_t(as_uint(p[0])&31)*6 : size_t(as_uint(p[1]));
            if (row+(owner?5:3)>size) return true;
            u32 base=0;
            if (kernel==SmallKernel::OwnerOffset) base=as_uint(p[4]);
            else memcpy(&base,cfg.data()+80,4);
            const auto entry=uint64_t(base)+3ull*(1ull+as_uint(p[2]));
            alignas(16) float matrix[12]{};
            bool valid=entry+3<=bones.size()/16 && (!owner || (base>=1533 && p[3]!=0));
            if (valid) {
                // Only three float4 rows, even for a multi-megabyte palette.
                copy_mapped(matrix,bones.data()+entry*16,sizeof(matrix));
                for (auto &v:matrix) v=owner?v/p[3]:v*p[0];
            }
            auto *out=dst+row*16;
            if (owner) {
                auto camera=cs.cb[1].read();
                if (camera.size()<45*16) return false;
                const float *m=matrix;
                float determinant=m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8]);
                float flag=valid && std::isfinite(determinant) && std::abs(determinant)>=1e-6f &&
                    std::isfinite(m[3]) && std::isfinite(m[7]) && std::isfinite(m[11]) ? 1.f:0.f;
                memcpy(out,cfg.data()+48,12);
                memcpy(out+12,p+1,4);
                memcpy(out+16,camera.data()+44*16,12);
                memcpy(out+28,&flag,4);
                out+=32;
            }
            memcpy(out,matrix,sizeof(matrix));
        } else {
            if (kernel==SmallKernel::HeightRows245) p+=245*4;
            bool many=kernel==SmallKernel::HeightRows || kernel==SmallKernel::HeightRows245;
            auto n=std::min({many?size_t(as_uint(p[1])):size_t(16),size_t(cs.groups[0])*16,size,cfg.size()/16});
            float scale=p[0];
            if (kernel==SmallKernel::HeightSelected) {
                auto selected=cs.inputs[1].read();
                float flag=0;
                if (selected.size()>=4) memcpy(&flag,selected.data(),4);
                if (!flag) scale=1;
            }
            copy_mapped(dst,cfg.data(),n*16);
            for (size_t i=0;i<n;++i) if(i%16<3 || (i%16>=6 && i%16<9)) {
                float v[3];
                memcpy(v,dst+i*16,sizeof(v));
                for (auto &axis:v) axis*=scale;
                memcpy(dst+i*16,v,sizeof(v));
            }
        }
    }
    ++output.data->revision;
    return true;
}
}
