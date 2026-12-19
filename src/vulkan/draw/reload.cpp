#include "variants.h"
#include "vulkan/runtime_state.h"

namespace ef::vk {
namespace {
void clear_script_modules(GraphicsShader &source) {
    std::erase_if(source.variants,[&](const auto &entry) {
        if (std::get<1>(entry.first)!=FragmentMode::Script) return false;
        if (entry.second) api.DestroyShaderModule(source.device,entry.second,nullptr);
        return true;
    });
}
}

void pin_script(VkCommandBuffer cmd,GraphicsPipeline &layout,bool wide) {
    auto &owner=layout.scriptOwners[wide];
    if (!owner) {
        owner=std::make_shared<CustomPipeline>();
        owner->device=rt->device;
        owner->pipeline=layout.script.get(wide,false);
    }
    auto &pins=rt->recordings[cmd].pins;
    if (pins.empty() || pins.back().get()!=owner.get()) pins.push_back(owner);
}

// Predicate commands contain VM-local IDs, so relink them on every reload.
// Only the ordered shader rewrites affect the compiled script variants.
void reload_graphics(bool rulesChanged) {
    rt->offscreen.reset();
    rt->watchViewport.store(rt->scripts.stats().graphicsPasses!=0,std::memory_order_relaxed);
    rt->watchVertices.store(rt->scripts.stats().vertexSelectors!=0,std::memory_order_relaxed);
    rt->watchShaderCommands=rt->watchScaledCommands=false;
    rt->scaledVertices.store(false,std::memory_order_relaxed);
    rt->graphicsSources.clear();
    rt->desc.maskInputs.clear();
    if (rulesChanged) for (auto &[_,shader]:rt->desc.graphicsShaders)
        if (shader) clear_script_modules(*shader);
    const bool enabled=!rt->scripts.shader_rules().empty();
    for (auto &[_,p]:rt->pipelines) {
        p.custom.clear();
        p.blends.clear();
        p.normals.clear();
        p.normalBlends.clear();
        p.shaderMatches.reset();
        rt->link_shaders(p);
        if (!rulesChanged) continue;
        // The original shader handle may already be gone. Recipe references
        // keep the source alive independently of the live module registry.
        if (p.pixelSource) clear_script_modules(*p.pixelSource);
        p.clear_script(rt->device);
        p.script.enabled[0]=enabled && p.recipe && p.layout && p.layout->extended &&
            p.pixelSource && p.perVertex[0] && p.perVertex[2] &&
            (p.ps.outputs==3 || p.ps.outputs==31 || rt->scripts.stats().maskRules);
    }
}
}
