#include "hunting.h"
#include "vulkan/runtime_state.h"
#include <sstream>

namespace ef::vk {
namespace {
// Never print driver handles or contents. Serial numbers are scoped to
// this runtime, so repeated bindings can be related without addresses.
void image(std::ostream &out,VkImageView handle) {
    auto found=rt->desc.imageViews.find(handle);
    if (found==rt->desc.imageViews.end()) {out<<'-';return;}
    const auto &view=found->second;
    auto im=rt->desc.images.find(view.image);
    if (im!=rt->desc.images.end()) {
        auto &source=im->second;
        out<<'i'<<source.serial<<'/'<<std::max(1u,source.width>>view.level)<<'x'
           <<std::max(1u,source.height>>view.level)<<'/'<<(view.format?view.format:source.format)
           <<'/'<<view.level<<'/'<<view.layer<<'/'<<std::hex<<source.hash<<std::dec;
        return;
    }
    for (const auto &[_,surface]:rt->surfaces) {
        if (auto id=surface.trace_image(rt->frame,view.image)) {
            out<<"swap"<<id<<'/'<<surface.extent.width<<'x'<<surface.extent.height<<'/'<<view.format;
            return;
        }
    }
    out<<'v'<<view.serial;
}
void buffer(std::ostream &out,VkBuffer handle,VkDeviceSize offset,VkDeviceSize range) {
    auto it=rt->buffers.find(handle);
    if (it==rt->buffers.end() || offset>=it->second.size) {out<<'-';return;}
    out<<'b'<<it->second.serial<<'/'<<offset<<'/'<<std::min(range,it->second.size-offset);
}
void stage(std::ostream &out,const CommandState &s,const Interface &shader,const char *name) {
    if (!shader.stage) return;
    out<<' '<<name<<'='<<std::hex<<shader.fingerprint<<std::dec;
    for (auto &slot:shader.bindings) {
        u32 dynamic{};
        auto value=descriptor(s,slot,dynamic);
        if (!value) continue;
        if (slot.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || slot.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
            slot.type==VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT || slot.type==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) {
            out<<' '<<name<<'t'<<slot.set<<'.'<<slot.binding<<'=';
            image(out,value->image.imageView);
        } else if (buffer_type(slot.type)) {
            out<<' '<<name<<'b'<<slot.set<<'.'<<slot.binding<<'=';
            buffer(out,value->buffer.buffer,value->buffer.offset+dynamic,value->buffer.range);
        }
    }
}
}

void Hunting::append(const CommandState &s,const GraphicsPipeline &p,const DrawEvent &e,bool skip) {
    // Only append() implies a manual capture. active() also includes
    // suppression by itself, which must never start image enumeration.
    for (auto &[chain,surface]:rt->surfaces)
        surface.capture_images(rt->frame,rt->device,chain,api.GetSwapchainImagesKHR);
    std::ostringstream out;
    out<<"hunt draw seq="<<seen<<" kind="<<(e.indexed?"indexed":"direct")
       <<" count="<<e.count<<" first="<<e.first<<" base="<<e.base<<" instances="<<e.instances
       <<" start="<<e.start<<" suppressed="<<skip;
    if (e.indexed) {
        if (e.hash) out<<" ib="<<std::hex<<*e.hash<<std::dec;
        out<<" index=";
        buffer(out,s.ib.buffer,s.ib.offset,s.indexSize?s.indexSize:VK_WHOLE_SIZE);
    }
    for (u32 i=0;i<p.perVertex.size();++i) if (p.perVertex[i] && s.vb[i].buffer) {
        out<<" vb"<<i<<'=';
        buffer(out,s.vb[i].buffer,s.vb[i].offset,s.sized[i]?s.sizes[i]:VK_WHOLE_SIZE);
        out<<'/'<<(p.dynamicStride?s.strides[i]:p.stride[i]);
    }
    auto &targets=s.dynamicTargets.known?s.dynamicTargets:p.targets;
    for (u32 i=0;i<targets.slots.size();++i) {
        auto view=attachment_view(s,targets,i);
        if (!view) continue;
        out<<" target"<<i<<'=';
        image(out,view);
    }
    stage(out,s,p.vs,"vs");
    stage(out,s,p.ps,"ps");
    out<<'\n';
    rows+=out.str();
}
} // namespace ef::vk
