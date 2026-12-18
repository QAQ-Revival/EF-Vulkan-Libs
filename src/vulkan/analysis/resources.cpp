#include "hunting.h"
#include "vulkan/runtime_state.h"
#include "vulkan/resources/texel_views.h"
#include <sstream>
#include <iomanip>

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
    if (shader.moduleHash) out<<' '<<name<<"Hash="<<std::hex<<std::setfill('0')<<std::setw(16)
                             <<shader.moduleHash<<std::setfill(' ')<<std::dec;
    for (auto &slot:shader.bindings) {
        u32 dynamic{};
        auto value=descriptor(s,slot,dynamic);
        if (slot.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || slot.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
            slot.type==VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT || slot.type==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) {
            out<<' '<<name<<'t'<<slot.set<<'.'<<slot.binding<<'=';
            if (value && slot.descriptors==1) image(out,value->image.imageView);
            else out<<'-'; // One observed element cannot establish an entire descriptor array.
            if (slot.dimension()) out<<' '<<name<<"dim"<<slot.set<<'.'<<slot.binding<<'='<<slot.dimension();
            continue;
        }
        if (!value) continue;
        if (slot.type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER) {
            out<<' '<<name<<'b'<<slot.set<<'.'<<slot.binding<<'=';
            if (const auto *view=live_texel(*value)) {
                const auto &b=view->window;
                buffer(out,b.buffer,b.offset,b.range);
                out<<' '<<name<<"fmt"<<slot.set<<'.'<<slot.binding<<'='<<view->format;
            } else out<<'-';
        } else if (buffer_type(slot.type)) {
            out<<' '<<name<<'b'<<slot.set<<'.'<<slot.binding<<'=';
            buffer(out,value->buffer.buffer,value->buffer.offset+dynamic,value->buffer.range);
        }
    }
}
}

void describe_image(std::ostream &out,VkImageView view) {image(out,view);}

namespace {
void image_handle(std::ostream &out,VkImage handle) {
    const auto found=rt->desc.images.find(handle);
    if (found!=rt->desc.images.end()) {
        const auto &im=found->second;
        out<<'i'<<im.serial<<'/'<<im.width<<'x'<<im.height<<'/'<<im.format;
        return;
    }
    for (const auto &[_,surface]:rt->surfaces)
        if (auto id=surface.trace_image(rt->frame,handle)) {
            out<<"swap"<<id<<'/'<<surface.extent.width<<'x'<<surface.extent.height<<'/'<<surface.format;
            return;
        }
    out<<'-';
}
}

bool Hunting::append_transfer(const CommandState &s,const char *kind,VkImage src,VkImage dst) {
    for (auto &[chain,surface]:rt->surfaces)
        surface.capture_images(rt->frame,rt->device,chain,api.GetSwapchainImagesKHR);
    std::ostringstream out;
    out<<"hunt transfer after="<<seen<<" kind="<<kind;
    if (s.huntRecording) out<<" recording="<<s.huntRecording;
    if (src) {
        out<<" src=";
        image_handle(out,src);
    }
    out<<" dst=";
    image_handle(out,dst);
    out<<'\n';
    auto row=out.str();
    if (row.size()>limit-rows.size()) return false;
    rows+=row;
    return true;
}

// t = sampled image, u = storage image, b = buffer read, w = writable storage buffer.
bool Hunting::append_dispatch(const CommandState &s,const DispatchEvent &e) {
    for (auto &[chain,surface]:rt->surfaces)
        surface.capture_images(rt->frame,rt->device,chain,api.GetSwapchainImagesKHR);
    std::ostringstream out;
    out<<"hunt dispatch after="<<seen<<" kind="<<(e.args?"indirect":"direct");
    if (e.args) {
        out<<" args=";
        buffer(out,e.args,e.offset,12);
    } else out<<" groups="<<e.x<<'x'<<e.y<<'x'<<e.z;
    if (e.baseX || e.baseY || e.baseZ) out<<" base="<<e.baseX<<'x'<<e.baseY<<'x'<<e.baseZ;
    if (s.huntRecording) out<<" recording="<<s.huntRecording;
    const auto *trace=s.compute.get();
    const ComputePipeline *program{};
    if (trace && trace->pipeline) {
        const auto found=rt->computePipelines.find(trace->pipeline);
        if (found!=rt->computePipelines.end()) program=&found->second;
    }
    if (!trace) out<<" bindings=untracked";
    else if (trace->unknown) out<<" bindings=partial";
    static const Interface unknown;
    const auto &cs=program?program->cs:unknown;
    if (!cs.stage) out<<" cs=-";
    else {
        out<<" cs="<<std::hex<<cs.fingerprint<<std::dec;
        if (cs.moduleHash) out<<" csHash="<<std::hex<<std::setfill('0')<<std::setw(16)<<cs.moduleHash
                              <<std::setfill(' ')<<std::dec;
        for (auto &slot:cs.bindings) {
            u32 dynamic{};
            const auto *value=trace?compute_descriptor(*trace,slot,dynamic):nullptr;
            const bool storage=slot.type==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            if (storage || slot.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || slot.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
                out<<" cs"<<(storage?'u':'t')<<slot.set<<'.'<<slot.binding<<'=';
                if (value && slot.descriptors==1) image(out,value->image.imageView);
                else out<<'-';
                continue;
            }
            if (!value) continue;
            if (slot.type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER) {
                out<<" csb"<<slot.set<<'.'<<slot.binding<<'=';
                if (const auto *view=live_texel(*value)) buffer(out,view->window.buffer,view->window.offset,view->window.range);
                else out<<'-';
            } else if (buffer_type(slot.type)) {
                const bool written=slot.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && !slot.readOnly;
                out<<" cs"<<(written?'w':'b')<<slot.set<<'.'<<slot.binding<<'=';
                buffer(out,value->buffer.buffer,value->buffer.offset+dynamic,value->buffer.range);
            }
        }
    }
    out<<'\n';
    auto row=out.str();
    if (row.size()>limit-rows.size()) return false;
    rows+=row;
    if (program && filter.shaders && program->words && cs.moduleHash) save_program(cs.moduleHash,*program->words,".comp.spv");
    return true;
}

bool Hunting::append(const CommandState &s,const GraphicsPipeline &p,const DrawEvent &e,bool skip) {
    // Only append() implies a manual capture. active() also includes
    // suppression by itself, which must never start image enumeration.
    for (auto &[chain,surface]:rt->surfaces)
        surface.capture_images(rt->frame,rt->device,chain,api.GetSwapchainImagesKHR);
    std::ostringstream out;
    out<<"hunt draw seq="<<seen<<" kind="<<(e.indexed?"indexed":"direct")
       <<" count="<<e.count<<" first="<<e.first<<" base="<<e.base<<" instances="<<e.instances
       <<" start="<<e.start<<" suppressed="<<skip;
    if (skip) out<<" action=suppress";
    if (e.indirect) out<<" indirect="<<(e.indirect-1);
    if (e.preserved) out<<" action=original preserved="<<e.preserved;
    if (s.huntRecording) out<<" recording="<<s.huntRecording<<" pass="<<s.passScope.serial;
    if (e.indexed) {
        if (e.hash) out<<" ib="<<std::hex<<*e.hash<<std::dec;
        const u32 width=s.type==VK_INDEX_TYPE_UINT16?2:s.type==VK_INDEX_TYPE_UINT32?4:0;
        if (width) out<<" indexBytes="<<width;
        out<<" index=";
        buffer(out,s.ib.buffer,s.ib.offset,s.indexSize?s.indexSize:VK_WHOLE_SIZE);
    }
    for (u32 i=0;i<p.perVertex.size();++i) if (p.perVertex[i] && s.vb[i].buffer) {
        out<<" vb"<<i<<'=';
        buffer(out,s.vb[i].buffer,s.vb[i].offset,s.sized[i]?s.sizes[i]:VK_WHOLE_SIZE);
        out<<'/'<<(p.dynamicStride?s.strides[i]:p.stride[i]);
    }
    auto &targets=s.dynamicTargets.known?s.dynamicTargets:p.targets;
    const auto extent=s.dynamicTargets.known?s.dynamicExtent:s.framebuffer?s.framebuffer->extent:VkExtent2D{};
    if (extent.width && extent.height) out<<" width="<<extent.width<<" height="<<extent.height;
    if (targets.known) out<<" outputs="<<targets.colors<<" depth="<<targets.depth;
    for (u32 i=0;i<targets.slots.size();++i) {
        auto view=attachment_view(s,targets,i);
        if (!view) continue;
        out<<" target"<<i<<'=';
        image(out,view);
        if (i<8) {
            const bool written=p.ps.stage==VK_SHADER_STAGE_FRAGMENT_BIT && (p.ps.outputs&(1u<<i));
            out<<" rgb"<<i<<'='<<(written?p.colour.name(i):"unknown");
            // Colour then alpha: source factor, destination factor, operation. Then the write mask.
            const auto &b=p.colour.blends[i];
            if (written && p.colour.slots[i]==ColourOutput::Mode::Blend)
                out<<" blend"<<i<<'='<<b.srcColorBlendFactor<<','<<b.dstColorBlendFactor<<','<<b.colorBlendOp<<','
                   <<b.srcAlphaBlendFactor<<','<<b.dstAlphaBlendFactor<<','<<b.alphaBlendOp<<','<<b.colorWriteMask;
            else if (written && p.colour.slots[i]!=ColourOutput::Mode::Unknown && b.colorWriteMask!=15)
                out<<" mask"<<i<<'='<<b.colorWriteMask;
        }
    }
    stage(out,s,p.vs,"vs");
    stage(out,s,p.ps,"ps");
    out<<'\n';
    auto row=out.str();
    if (row.size()>limit-rows.size()) return false;
    rows+=row;
    return true;
}

// Both hooks hold the command-state lock. A script may end a frame or
// reload before returning, so never attach a decision to a different row.
void Hunting::resolve(uint64_t receipt,const HuntResult &r) noexcept {
    if (!receipt || pending!=receipt || rows.empty()) return;
    pending=0;
    try {
        std::ostringstream out;
        out<<" action="<<r.action;
        if (r.failure) out<<" failure="<<r.failure<<" packet="<<r.packet;
        if (r.game || r.variant || r.custom || r.retained)
            out<<" game="<<r.game<<" variant="<<r.variant<<" custom="<<r.custom
               <<" retained="<<r.retained<<" layers="<<r.layers;
        auto tail=out.str();
        if (tail.size()<=limit-rows.size()) rows.insert(rows.size()-1,tail);
    } catch (...) { /* The input record remains valid. */ }
}
} // namespace ef::vk
