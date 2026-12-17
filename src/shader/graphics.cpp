#include "graphics.h"
#include <spirv/unified1/spirv.h>
#include <algorithm>

namespace ef {
const GraphicsSource &graphics_source(GraphicsSources &cache,const std::filesystem::path &file,
                                      VkShaderStageFlagBits stage,bool invertY) {
    invertY=invertY && stage==VK_SHADER_STAGE_VERTEX_BIT;
    auto [it,created]=cache.try_emplace(std::tuple{file,stage,invertY});
    auto &shader=it->second;
    if (created) {
        std::string body,error;
        if (!include_file(file,body)) return shader;
        shader.words=compile_hlsl(body,stage,error,invertY);
        if (!shader.words.empty()) shader.reflection=reflect(shader.words);
    }
    return shader;
}

GraphicsLink graphics_varyings(const Interface &vs,const Interface &ps) {
    if (vs.stage!=VK_SHADER_STAGE_VERTEX_BIT || ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || vs.complexIO || ps.complexIO)
        return {"stage-interface"};
    for (u32 i=0;i<ps.inputFormat.size();++i)
        if (ps.inputFormat[i] && vs.outputFormat[i]!=ps.inputFormat[i])
            return {"varying",i,vs.outputFormat[i],ps.inputFormat[i]};
    return {};
}

namespace {
// HLSL shifts match compile_hlsl(). Keep the game's stage-specific slot
// ordering. Both stages can read the private parameter table.
const Register *match(const Register &r,const Interface &base) {
    if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.binding<base.cb.size()) return &base.cb[r.binding];
    if (r.type==VK_DESCRIPTOR_TYPE_SAMPLER && r.binding>=224) {
        u32 index=r.binding-224;
        for (auto &b:base.bindings) if (b.type==VK_DESCRIPTOR_TYPE_SAMPLER && !index--) return &b;
    }
    if ((r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
         r.type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER) &&
        r.binding>=32 && r.binding-32<base.t.size()) return &base.t[r.binding-32];
    return nullptr;
}
}

GraphicsLink link_graphics(const GraphicsSource &shader,const Interface &base,u32 extraSet,
                           std::vector<u32> &words,u32 &usesExtra) {
    const auto &iface=shader.reflection;
    if (shader.words.size()<5) return {"compile"};
    if (!iface.stage || iface.stage!=base.stage || iface.complexIO) return {"stage-interface"};
    if (iface.stage==VK_SHADER_STAGE_VERTEX_BIT)
        for (u32 i=0;i<iface.inputFormat.size();++i)
            if (iface.inputFormat[i] && iface.inputFormat[i]!=base.inputFormat[i])
                return {"vertex-input",i,base.inputFormat[i],iface.inputFormat[i]};
    struct Destination {u32 set,binding,seen{};};
    std::map<u32,Destination> slots;
    for (auto &r:iface.bindings) {
        if (r.set || r.descriptors!=1) return {"descriptor-array",r.binding};
        if (extraSet && r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.binding==15 && r.size==4096) {
            slots[r.id]={extraSet,0};usesExtra|=1;continue;
        }
        if (iface.stage==VK_SHADER_STAGE_FRAGMENT_BIT && extraSet) {
            if (r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && r.float2D() &&
                r.binding>=132 && r.binding<=134) {
                slots[r.id]={extraSet,r.binding-131};usesExtra|=1u<<(r.binding-131);continue;
            }
        }
        auto original=match(r,base);
        if (!original) return {"missing-binding",r.binding};
        if (original->type!=r.type || original->descriptors!=1 ||
            original->uintImage!=r.uintImage || original->sintImage!=r.sintImage ||
            original->sampled2D!=r.sampled2D || original->imageKind!=r.imageKind ||
            (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER && !original->readOnly) ||
            (r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && (!r.dimension() || r.imageKind==Register::Multisample ||
                                                        r.imageKind==Register::MultisampleArray)) ||
            (r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && (!r.stride || r.stride!=original->stride ||
                (original->readOnly && !r.readOnly))) ||
            (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.size>original->size)) return {"binding-layout",r.binding};
        slots[r.id]={original->set,original->binding};
    }
    words=shader.words;
    for (size_t i=5;i<words.size();) {
        const auto n=words[i]>>16,op=words[i]&0xffff;
        if (!n || n>words.size()-i) return {"invalid-module"};
        if (op==SpvOpDecorate && n==4) {
            auto found=slots.find(words[i+1]);
            if (found!=slots.end()) {
                auto &dst=found->second;
                if (words[i+2]==SpvDecorationDescriptorSet) {words[i+3]=dst.set;dst.seen|=1;}
                if (words[i+2]==SpvDecorationBinding) {words[i+3]=dst.binding;dst.seen|=2;}
            }
        }
        i+=n;
    }
    for (const auto &[_,slot]:slots) if (slot.seen!=3) return {"binding-decoration",slot.binding};
    return {};
}
} // namespace ef
