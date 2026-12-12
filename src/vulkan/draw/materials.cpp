#include "vulkan/runtime_state.h"
#include "packet.h"
#include "vulkan/resources/images.h"

namespace ef::vk {
void material_bindings(const CommandState &state,GraphicsPipeline &layout,ef::Input &input) {
    auto &stage=layout.ps;
    input.pixelViews=u32(stage.t.size());
    std::array<u32,128> formats{};
    for(size_t i=0;i<stage.t.size() && i<128;++i) {
        auto &r=stage.t[i];
        if (!r.sampled2D) continue;
        u32 dynamicOffset=0;
        auto *entry=descriptor(state,r,dynamicOffset);
        if (!entry) continue;
        auto view=rt->desc.imageViews.find(entry->image.imageView);
        if (view==rt->desc.imageViews.end()) continue;
        auto im=rt->desc.images.find(view->second.image);
        if (im==rt->desc.images.end()) continue;
        input.imageHashes[i]=im->second.hash;
        const auto fmt=view->second.format?view->second.format:im->second.format;
        if (fmt && (im->second.width>4 || im->second.height>4)) layout.materialFormats[i]=fmt;
        formats[i]=layout.materialFormats[i]?layout.materialFormats[i]:fmt;
    }
    if (stage.outputs!=3 && stage.outputs!=31) return;
    const bool shadow=stage.outputs==31;
    if (shadow) input.discardSlot=stage.discardSlot;
    if (!shadow && stage.rainSlot>=0 && stage.rainSlot<128) {
        input.rainSlot=stage.rainSlot;
        input.singleRainSample=stage.singleRainSample;
    }
    int first=-1,linear=-1;
    auto &roles=input.materials;
    for(size_t j=0;j<stage.sampled.size() && j<8;++j) {
        auto i=stage.sampled[j];
        if (i>=formats.size() || stage.t[i].set!=1 || !formats[i] ||
            int(i)==stage.rainSlot || int(i)==stage.discardSlot) continue;
        auto format=formats[i];
        if (format==83) {if (roles[2]<0) roles[2]=int(i);continue;}
        if (first<0) first=int(i);
        const bool srgb=format==99 || format==72 || format==75 || format==78 || format==29 || format==91;
        if (shadow) {
            if (srgb && roles[0]<0) roles[0]=int(i);
        } else if (roles[0]<0) roles[0]=int(i);
        else if (format==98) {
            if (roles[1]<0) roles[1]=int(i);
            else if (linear<0) linear=int(i);
        }
    }
    if (roles[0]<0) roles[0]=first;
    if (roles[2]<0) roles[2]=linear;
    if (roles[0]>=0) input.pixelFilter=rt->scripts.material_filter(shadow);
}
} // namespace ef::vk
