#include "buffer_ref.h"
#include "vulkan/runtime_state.h"
#include <algorithm>

namespace ef::vk {
namespace {
bool uses(const Interface &shader,const Register &slot) {
    return std::any_of(shader.bindings.begin(),shader.bindings.end(),[&](const auto &reg) {
        return reg.set==slot.set && reg.binding==slot.binding;
    });
}
}

// A REF can borrow an already readable game binding for this draw. The
// binding must still name the same live allocation and the same window.
// Never infer lifetime or visibility from a stored handle alone.
VkDescriptorBufferInfo buffer_ref(const CommandState &state,const GraphicsPipeline &pipeline,
                                  DrawSlots::Stage stage,const Register &target,const View &view) {
    if (!view.data || !view.data->bufferSerial || !view.length || !target.readOnly ||
        target.descriptors!=1) return {};
    const bool constant=stage==DrawSlots::VertexConstants || stage==DrawSlots::PixelConstants;
    const bool vertex=stage==DrawSlots::VertexConstants || stage==DrawSlots::VertexViews;
    const auto &shader=vertex?pipeline.vs:pipeline.ps;
    const auto &other=vertex?pipeline.ps:pipeline.vs;
    const auto &slots=constant?shader.cb:shader.t;
    const int index=view.original-DrawSlots::source_slot(stage,0);
    if (index<0 || index>=(constant?16:128) || size_t(index)>=slots.size()) return {};
    const auto &source=slots[index];
    if (source.descriptors!=1 || !source.readOnly || source.type!=target.type ||
        source.type!=(constant?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)) return {};
    if (!constant && (!source.stride || source.stride!=target.stride || view.offset%source.stride ||
                      view.length%source.stride)) return {};
    if (uses(other,target) && !uses(other,source)) return {};

    u32 dynamicOffset=0;
    const auto *entry=descriptor(state,source,dynamicOffset);
    if (!entry || !entry->buffer.buffer) return {};
    const auto &binding=entry->buffer;
    auto found=rt->buffers.find(binding.buffer);
    if (found==rt->buffers.end() || found->second.serial!=view.data->bufferSerial) return {};
    const auto size=found->second.size;
    if (binding.offset>=size || dynamicOffset>=size-binding.offset) return {};
    const auto base=binding.offset+dynamicOffset;
    const auto available=std::min(binding.range,size-base);
    if (base!=view.data->bindingOffset || view.data->bindingLength>available ||
        view.offset>=view.data->bindingLength || view.length>view.data->bindingLength-view.offset) return {};
    const auto alignment=constant?rt->uniformRefAlignment:rt->storageRefAlignment;
    if (!alignment || (base+view.offset)%alignment) return {};
    // Include the donor's dynamic offset exactly once. The replacement
    // descriptor uses zero for the destination's dynamic offset.
    return {binding.buffer,base+view.offset,view.length};
}
}
