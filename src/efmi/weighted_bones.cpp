#include "weighted_bones.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace ef {
namespace {
using Matrix=std::array<float,12>;
constexpr size_t row=4*sizeof(float);

bool integer(float f) {
    return f>=0 && f<4294967296.f && std::trunc(f)==f;
}
}

// A table row is a destination bone followed by one weight per source
// bone. Only the two small pose windows are read from the game allocation.
bool weighted_bones(Compute &cs) {
    const auto &p=cs.params;
    if (cs.groups[1]!=1 || cs.groups[2]!=1 || !integer(p[0]) || !integer(p[1]) ||
        !integer(p[2]) || !integer(p[4]) || !std::isfinite(p[3]) || !std::isfinite(p[5])) return false;
    const size_t count=u32(p[0]),columns=u32(p[1]),start=u32(p[2]),span=u32(p[4]);
    const float body=p[5]>0?p[5]:1.f;
    if (!count || !columns || span%3 || count>span/3 || count>size_t(cs.groups[0])*64) return false;
    const auto &src=cs.inputs[0],&map=cs.inputs[1],&dst=cs.uav[0];
    if (!src.data || !map.data || !dst.data || dst.data->mapped || map.data->mapped ||
        dst.data==src.data || dst.data==map.data || map.data->format!="r32_float" ||
        (src.data->stride && src.data->stride!=row) || (dst.data->stride && dst.data->stride!=row)) return false;
    const auto config=cs.cb[0].read(),table=map.read();
    if (config.size()<88 || count>table.size()/sizeof(float)/(columns+1)) return false;
    u32 base[2];
    copy_mapped(base,config.data()+80,sizeof(base));
    if (base[0]<1536 && base[1]<1536) return true;
    const auto source=src.read();
    const auto capacity=dst.read().size()/row;
    const auto value=[&](size_t i) {
        float f;
        std::memcpy(&f,table.data()+i*sizeof(float),sizeof(f));
        return f;
    };
    // Check the complete write set first. A rejected invocation falls
    // through to the original compute pipeline with the previous data.
    size_t last=0;
    for (size_t side=0;side<2;++side) if (base[side]>=1536) {
        if (size_t(base[side])+3+3*columns>source.size()/row ||
            start+(side+1)*span>capacity) return false;
        last=start+(side+1)*span;
    }
    std::vector<bool> seen(span/3);
    for (size_t i=0;i<count;++i) {
        const auto offset=i*(columns+1);
        const auto bone=value(offset);
        if (!integer(bone) || u32(bone)>=seen.size() || seen[u32(bone)]) return false;
        seen[u32(bone)]=true;
        for (size_t j=1;j<=columns;++j) if (!std::isfinite(value(offset+j))) return false;
    }
    auto pose=std::make_unique_for_overwrite<Matrix[]>(columns);
    const auto written=std::max(dst.data->zeroFrom,dst.offset+last*row);
    auto output=dst.write();
    if (output.empty()) return false;
    for (size_t side=0;side<2;++side) if (base[side]>=1536) {
        copy_mapped(pose.get(),source.data()+(size_t(base[side])+3)*row,columns*sizeof(Matrix));
        for (size_t i=0;i<count;++i) {
            const auto offset=i*(columns+1);
            Matrix sum{};
            for (size_t j=0;j<columns;++j) {
                const float weight=value(offset+1+j);
                if (weight<=0) continue;
                for (size_t k=0;k<sum.size();++k) sum[k]+=pose[j][k]*weight;
            }
            // Mesh scale only affects the basis. Body scale also affects translation.
            for (size_t k=0;k<sum.size();++k) {
                if (k%4!=3) sum[k]*=p[3];
                sum[k]*=body;
            }
            const size_t target=start+side*span+3*size_t(value(offset));
            std::memcpy(output.data()+target*row,sum.data(),sizeof(sum));
        }
    }
    dst.data->zeroFrom=written;
    return true;
}
}
