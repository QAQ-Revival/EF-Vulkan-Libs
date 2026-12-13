#pragma once
#include <vulkan/vulkan.h>

namespace ef::vk {
// A static pipeline invalidates previously set dynamic values. Preserve
// viewport and scissor independently when the other state is static.
enum class RasterMode { Fixed, Dynamic, WithCount };

struct RasterRequirements {
    RasterMode viewport{},scissor{};
    bool add(VkDynamicState state) {
        switch (state) {
        case VK_DYNAMIC_STATE_VIEWPORT:viewport=RasterMode::Dynamic;break;
        case VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT:viewport=RasterMode::WithCount;break;
        case VK_DYNAMIC_STATE_SCISSOR:scissor=RasterMode::Dynamic;break;
        case VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT:scissor=RasterMode::WithCount;break;
        default:return false;
        }
        return true;
    }
};

template<class T> struct RasterValue {
    RasterMode mode{};
    T value{};
    void set(uint32_t first,uint32_t count,const T *p,bool withCount) {
        if (first || count!=1 || !p) {mode=RasterMode::Fixed;return;}
        mode=withCount?RasterMode::WithCount:RasterMode::Dynamic;
        value=*p;
    }
    const T *get(RasterMode required,uint32_t count,const T *fixed) const {
        if (required==RasterMode::Fixed) return count==1?fixed:nullptr;
        if (required!=mode || count!=(required==RasterMode::WithCount?0u:1u)) return nullptr;
        return &value;
    }
};

struct RecordedRaster {
    RasterValue<VkViewport> viewport;
    RasterValue<VkRect2D> scissor;
    bool any() const {return viewport.mode!=RasterMode::Fixed || scissor.mode!=RasterMode::Fixed;}
    void bind(const RasterRequirements &state) {
        if (state.viewport==RasterMode::Fixed) viewport={};
        if (state.scissor==RasterMode::Fixed) scissor={};
    }
};
}
