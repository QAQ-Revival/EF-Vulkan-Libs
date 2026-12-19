#pragma once
#include "vulkan/api.h"
#include "efmi/rules.h"
#include <memory>
#include <optional>

namespace ef::vk {
struct HdrScene {                 // one game frame's highlight source for the present that follows
    VkImageView colour{};         // runtime RGBA16F image: the game's scene colour before LogC grading
    VkExtent2D extent{};          // its rendered area
    VkImageView lut{};            // the game's grading LUT, as bound by its last post-processing draw
    uint32_t lutWidth{},lutHeight{};
    float scaleBias[4]{1,1,0,0};  // stand-in uv -> scene uv (uv*xy+zw), from the game's final blit
};
// Call under rt->guard. The scene recorded for the stand-in image about to be presented, or nothing
// when this frame has none; the encoder then shows the SDR picture alone.
std::optional<HdrScene> hdr_scene_for(VkImage standIn);

// Runtime side, all under rt->guard. A private image, never in the game's
// resource registry. Recordings that draw into it pin it, so a size change
// cannot free an image still in flight.
struct SceneTarget {
    VkDevice device{};
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory memory{};
    VkFramebuffer framebuffer{};
    VkExtent2D extent{};
    ~SceneTarget();
};
// One colour attachment, RGBA16F, no depth; ends in SHADER_READ_ONLY_OPTIMAL.
// Twin pipelines are created against it, so it exists before any image.
VkRenderPass hdr_scene_pass();
// The image for this render area; a different size replaces it.
std::shared_ptr<SceneTarget> hdr_scene_target(VkExtent2D extent);
struct SceneRecord {
    std::shared_ptr<SceneTarget> target;
    VkImageView lut{};
    uint64_t lutSerial{};
    u32 lutWidth{},lutHeight{};
    float scaleBias[4]{1,1,0,0};
};
void hdr_scene_register(VkImage standIn,SceneRecord record);
void release_hdr_scene();
}
