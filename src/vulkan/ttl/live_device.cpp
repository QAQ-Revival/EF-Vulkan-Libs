#include "live_device.h"
#include "vulkan/runtime_state.h"

namespace ef::ttl {
LiveDevice::LiveDevice(VkDevice device,PFN_vkGetDeviceProcAddr get,const VkPhysicalDeviceMemoryProperties &memory):
    layers(device,get,memory,1024ull<<20) {}

bool LiveDevice::begin(Pending &p,const vk::MemoryBudget &budget) {
    if (!budget.limit || (owner && frame==p.frame && owner!=p.cmd)) return false;
    if (!budgetSample || budgetSample!=budget.next) {
        layers.setHeadroom(layer_headroom(budget.limit,budget.usage));
        budgetSample=budget.next;
    }
    auto selected=layers.begin(p.frame,{p.colour.width,p.colour.height});
    if (!selected || selected->reserve(1)!=VK_SUCCESS) return false;
    p.layers=std::move(selected);
    owner=p.cmd;
    frame=p.frame;
    return true;
}

std::shared_ptr<const ReplayPipeline> LiveDevice::pipeline(const vk::GraphicsPipeline &g,
    const vk::CommandState &s,const vk::BatchDraw &draw,const Layer &layer) {
    if (!g.recipe || !g.layout || !g.layout->extended || !vk::rt->fxLayout ||
        g.vs.outputFormat[0]!=g.ps.inputFormat[0]) return {};
    auto fmt=g.vs.outputFormat[0];
    auto width=fmt==VK_FORMAT_R32G32_SFLOAT?2u:fmt==VK_FORMAT_R32G32B32A32_SFLOAT?4u:0u;
    if (!width) return {};
    for (auto &entry:captures) {
        if (entry.original!=s.pipeline || entry.selected!=draw.pipeline) continue;
        if (!entry.program) return {};
        if (entry.program->matches(g,s,draw)) {
            auto input=ReplayInput::from(g.recipe->snapshot,g,s,draw);
            if (input && *input==entry.program->input) return entry.program;
        }
    }
    auto [it,created]=masks.try_emplace(std::pair{g.layout->extras,width});
    std::string error;
    if (created && !it->second.compile(g.layout->extras,width,error)) return {};
    if (it->second.words.empty()) return {};
    auto pipeline=ReplayPipeline::build(g,s,draw,layer,it->second,vk::rt->fxLayout,g.layout,vk::api);
    if (captures.size()>=64) captures.erase(captures.begin());
    captures.push_back({s.pipeline,draw.pipeline,pipeline});
    return pipeline;
}
} // namespace ef::ttl

namespace ef::vk {
void forget_capture(VkPipeline pipeline) noexcept {
    if (!rt->transparency) return;
    std::erase_if(rt->transparency->captures,[&](const auto &item) {
        return item.original==pipeline;
    });
}
}
