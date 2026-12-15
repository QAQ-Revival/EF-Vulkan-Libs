#include "pending.h"
#include "vulkan/runtime_state.h"
#include "vulkan/resources/textures.h"

namespace ef::ttl {
// The original indirect draw still binds the sampled view, so the game
// already retains it through submission. Only accept read-only 2D uploads
// with unchanged view, allocation and content generations. An intervening
// image transition cancels the entire recording's pending group.
bool Pending::retain(Sample sample,uint64_t stamp,const vk::DescriptorState &d) {
    if (!stamp || sample.layout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return false;
    auto view=d.imageViews.find(sample.view);
    if (view==d.imageViews.end() || view->second.serial!=stamp) return false;
    const auto image=view->second.image;
    auto item=d.images.find(image);
    if (image==colourImage || image==depthImage || item==d.images.end() ||
        !item->second.sampledUpload || !item->second.serial) return false;
    auto [it,added]=samples.try_emplace(sample.view,image,stamp,item->second.serial,item->second.revision);
    const auto &s=it->second;
    return added || (s.image==image && s.viewStamp==stamp && s.imageStamp==item->second.serial &&
                     s.revision==item->second.revision);
}

bool Pending::current(const vk::DescriptorState &d) const noexcept {
    for (const auto &[handle,s]:samples) {
        auto view=d.imageViews.find(handle);
        auto image=d.images.find(s.image);
        if (view==d.imageViews.end() || view->second.image!=s.image || view->second.serial!=s.viewStamp ||
            image==d.images.end() || image->second.serial!=s.imageStamp ||
            image->second.revision!=s.revision) return false;
    }
    return true;
}

bool Pending::snapshot(VkDescriptorBufferInfo &b,uint64_t stamp,u32 offset) const {
    if (!stamp || !b.range || b.range>65536 || b.offset>VK_WHOLE_SIZE-offset) return false;
    auto src=vk::rt->buffers.find(b.buffer);
    auto state=vk::rt->commands.find(cmd);
    if (state==vk::rt->commands.end() || src==vk::rt->buffers.end() ||
        src->second.serial!=stamp || src->second.gpuWritable) return false;
    auto view=vk::game_view({b.buffer,b.offset+offset},b.range,16,-1,&state->second);
    auto bytes=view.read();
    if (bytes.size()!=b.range) return false;
    auto copy=vk::stream(cmd,bytes);
    if (!copy.buffer) return false;
    b={copy.buffer,copy.offset,b.range};
    return true;
}
} // namespace ef::ttl
