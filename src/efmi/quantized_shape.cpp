#include "quantized_shape.h"
#include "core_kernels.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace ef {
namespace {
constexpr size_t header=32,record=33*16;
constexpr u32 keys=127;
View buffer(size_t size) {
    View v{std::make_shared<Data>()};
    v.data->bytes=std::make_shared<Bytes>(size);
    v.data->stride=4;
    return v;
}

bool numeric(const View &v,std::string_view narrow,std::string_view wide) {
    return v.data && !v.data->image && !v.data->mapped &&
        ((v.data->stride==2 && v.data->format==narrow) || (v.data->stride==4 && v.data->format==wide));
}
}

View quantized_shape(const View &base,const View &config,const View &ids,const View &offsets,
                     std::span<const ShapeWeight> weights) {
    if (!base.data || base.data->mapped || base.data->image || base.data->stride<12 ||
        base.data->stride%4 || !base.size() || base.size()%base.data->stride || weights.empty()) return {};
    if (std::all_of(weights.begin(),weights.end(),[](auto &w){return w.value==0;})) return base.copy();
    if (!config.data || config.data->image || config.data->mapped || config.data->stride!=16 ||
        config.data->format!="r32g32b32a32_uint" ||
        !numeric(ids,"r16_uint","r32_uint") || !numeric(offsets,"r16_float","r32_float")) return {};
    const auto cfg=config.read();
    if (cfg.size()<=header || (cfg.size()-header)%record) return {};
    const auto batches=(cfg.size()-header)/record,vertices=base.size()/base.data->stride;
    if (vertices>(256u<<20)/12 || batches>100) return {}; // EFMI cfg_sk_max_batch_count
    const auto entries=ids.size()/ids.data->stride;
    if (ids.size()%ids.data->stride || offsets.size()!=entries*3*offsets.data->stride) return {};
    auto word=[&](size_t offset) {
        u32 value;
        std::memcpy(&value,cfg.data()+offset,4);
        return value;
    };
    for (u32 i:{0u,1u,2u,4u,5u,6u})
        if (!std::isfinite(std::bit_cast<float>(word(4*i)))) return {};

    Compute cs{};
    cs.inputs[0]=config;cs.inputs[1]=ids;cs.inputs[2]=offsets;
    cs.uav[3]=buffer(batches*128*4);
    auto values=cs.uav[3].write();
    std::array<bool,100> active{};
    for (const auto &[index,value]:weights) {
        const auto batch=index/keys;
        if (batch>=batches || !std::isfinite(value)) return {};
        if (!value) continue;
        active[batch]=true;
        std::memcpy(values.data()+(index+batch)*4,&value,4);
    }
    // The inner kernels are the same native CPU operations used by the
    // compatibility path. No script dispatch or external shaders are needed.
    cs.uav[0]=buffer(vertices*12);
    for (u32 batch=0;batch<batches;++batch) if (active[batch]) {
        const auto start=header+batch*record;
        const auto first=word(start);
        const auto table=start+16;
        if (word(table)) return {};
        u32 prev=0;
        for (u32 i=1;i<=keys;++i) {
            const auto next=word(table+4*i);
            if (next<prev || uint64_t(first)+next>entries) return {};
            prev=next;
        }
        cs.groups={(prev+31)/32,1,1};
        cs.params[0]=float(batch);
        if (!core_dispatch(CoreKernel::LoadShape,cs)) return {};
    }
    auto result=base.copy();
    if (!result.data) return {};
    cs.inputs[1]=base;
    cs.uav[2]=result;
    cs.groups={u32((vertices+63)/64),1,1};
    cs.params[0]=0;cs.params[1]=float(vertices);
    cs.params[2]=cs.params[3]=float(base.data->stride/4);
    if (size_t(cs.params[1])!=vertices || !core_dispatch(CoreKernel::DequantizeShape,cs)) return {};
    return result;
}
} // namespace ef
