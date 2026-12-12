#include "machine.h"
#include "efmi/small_kernels.h"
#include <algorithm>
#include <cmath>

namespace ef::script {
void Machine::apply_proportions(Id id) {
    const auto &op=program.proportions[id];
    Compute local;
    const auto scale=eval(op.scale);
    if (!(scale>0 && std::isfinite(scale))) throw Fault{"invalid pose scale"};
    local.params[0]=scale;
    local.cb[0]=source(op.config);
    const auto &config=local.cb[0];
    if (!config.data || config.data->image) throw Fault{"missing pose config"};
    View output;
    if (op.weight) {
        const auto weight=eval(op.weight);
        auto vertices=source(op.vertices);
        if (!std::isfinite(weight) || !vertices.data || vertices.data->image ||
            (vertices.data->stride!=16 && vertices.data->stride!=40)) throw Fault{"invalid head input"};
        auto stride=vertices.data->stride;
        output=vertices.copy();
        if (!output || !output.size() || output.size()%stride) throw Fault{"invalid head stream"};
        if (weight!=0) {
            local.inputs[0]=source(op.palette);
            local.inputs[2]=source(op.field);
            const auto row=eval(op.bone);
            if (std::signbit(row) || !(row<16777216.f && row==std::trunc(row))) throw Fault{"invalid head bone"};
            local.params[1]=weight;
            local.params[2]=row;
            local.params[3]=1;
            const auto kind=stride==16?SmallKernel::Head16:SmallKernel::Head40;
            const auto count=output.size()/stride;
            for (size_t first=0;first<count;first+=4096) {
                const auto n=std::min<size_t>(4096,count-first);
                local.groups={u32((n+63)/64),1,1};
                auto &part=local.uav[5];
                part=output;
                part.offset+=first*stride;
                part.length=n*stride;
                if (!run_small(kind,local)) throw Fault{"invalid head field or pose"};
            }
        }
    } else {
        const auto count=eval(op.count);
        if (!(count>=1 && count<=256 && count==std::trunc(count)) ||
            config.size()<size_t(count)*InstanceWindow::size) throw Fault{"invalid height range"};
        output=config.copy();
        if (!output) throw Fault{"unreadable height input"};
        if (scale!=1.f) {
            local.params[1]=count*16;
            local.groups={u32(count),1,1};
            local.uav[0]=output;
            if (!run_small(SmallKernel::HeightRows,local)) throw Fault{"height transform"};
        }
    }
    auto &dst=view(op.output,0,true);
    assign_binding(op.output,dst,std::move(output));
}
} // namespace ef::script
