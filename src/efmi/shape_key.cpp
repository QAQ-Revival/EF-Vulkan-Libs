#include "shape_key.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <emmintrin.h>

namespace ef {
bool apply_shape_key(const View &output,const View &base,const View &shape,float weight,size_t vertices) {
    auto stream=[](const View &v) {
        return v.data && !v.data->mapped && !v.data->image && v.data->stride==16 && v.offset%16==0;
    };
    if (!stream(output) || !stream(base) || !stream(shape) || !std::isfinite(weight) ||
        output.data==base.data || output.data==shape.data) return false;
    const auto size=output.read().size();
    if (!size || size%16) return false;
    const auto length=std::min(vertices,size/16)*16;
    if (!length || !weight) return true;
    const auto from=base.read(),to=shape.read();
    if (from.size()<length || to.size()<length || from.size()%16 || to.size()%16) return false;
    auto dst=output.write();
    if (dst.size()<length) return false;
    const auto xyz=_mm_castsi128_ps(_mm_set_epi32(0,-1,-1,-1));
    const auto factor=_mm_set1_ps(weight);
    auto load=[](const unsigned char *p) {
        __m128 value;
        std::memcpy(&value,p,16);
        return value;
    };
    for (size_t i=0;i<length;i+=16) {
        const auto original=load(dst.data()+i);
        const auto before=_mm_and_ps(load(from.data()+i),xyz);
        const auto after=_mm_and_ps(load(to.data()+i),xyz);
        const auto delta=_mm_mul_ps(_mm_sub_ps(after,before),factor);
        const auto position=_mm_and_ps(xyz,_mm_add_ps(_mm_and_ps(original,xyz),delta));
        const auto result=_mm_or_ps(position,_mm_andnot_ps(xyz,original));
        std::memcpy(dst.data()+i,&result,16);
    }
    return true;
}
} // namespace ef
