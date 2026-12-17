#pragma once
#include "machine.h"

namespace ef::script {
inline float shader_query(Machine &vm,const std::string &n,const std::string &method,Id argument) {
    const auto *input=vm.input;
    if (!input) return 0;
    const auto &stage=n=="vs"?input->vertex:input->pixel;
    const auto &sizes=n=="vs"?input->vsSize:input->psSize;
    const bool cb=method.starts_with("cb_");
    if (method=="srv_first_slot" || method=="srv_last_slot" || method=="srv_slot_count" ||
        method=="cb_first_slot" || method=="cb_last_slot" || method=="cb_slot_count") {
        const bool total=method.ends_with("_count"),reverse=method.ends_with("_last_slot");
        const u32 limit=cb?16:128;
        u32 count=0;
        for (u32 i=0;i<limit;++i) {
            const u32 k=reverse?limit-1-i:i;
            bool exists=cb?stage.cbType[k]!=0:stage.type[k]!=0;
            // A synthetic input may supply views without shader metadata.
            // In a real draw later slot rebindings cannot alter a declaration.
            if (!exists && !stage.declared)
                exists=cb?sizes[k]!=0:bool(vm.view(vm.program.intern(n+"-t"+std::to_string(k))));
            if (!exists) continue;
            if (!total) return float(k);
            ++count;
        }
        return total?float(count):-1.f;
    }
    const auto slot=vm.eval(argument);
    const u32 index=slot>=0 && slot<128?u32(slot):128;
    if (method=="cb_size") return index<16 && (stage.cbType[index] || (!stage.declared && sizes[index]))?
        float(sizes[index]):-1.f;
    if (method=="cb_type") return index<16?float(stage.cbType[index]):0;
    if (method=="srv_stride" || method=="srv_type" || method=="srv_dimension") {
        if (index>=128 || (stage.declared && !stage.type[index])) return method=="srv_type"?0.f:-1.f;
        if (stage.type[index]) {
            if (method=="srv_type") return float(stage.type[index]);
            if (method=="srv_dimension") return float(stage.dimension[index]);
            return float(stage.stride[index]);
        }
        auto &v=vm.view(vm.program.intern(n+"-t"+std::to_string(index)));
        if (method=="srv_stride") return v.data?float(v.data->stride):-1.f;
        if (method=="srv_dimension") return v.data?(v.data->image?4.f:1.f):-1.f;
        return v ? 1.f : 0.f;
    }
    throw Fault{"unknown shader property "+method};
}
} // namespace ef::script
