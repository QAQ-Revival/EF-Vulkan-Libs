#include "graphics.h"
#include <spirv/unified1/spirv.h>
#include <algorithm>

namespace ef {
const GraphicsSource &graphics_source(GraphicsSources &cache,const std::filesystem::path &file,VkShaderStageFlagBits stage) {
    auto [it,created]=cache.try_emplace(std::pair{file,stage});
    auto &shader=it->second;
    if (created) {
        std::string body,error;
        if (!include_file(file,body)) return shader;
        shader.words=compile_hlsl(body,stage,error);
        if (!shader.words.empty()) shader.reflection=reflect(shader.words);
    }
    return shader;
}

bool graphics_varyings(const Interface &vs,const Interface &ps) {
    if (vs.stage!=VK_SHADER_STAGE_VERTEX_BIT || ps.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || vs.complexIO || ps.complexIO)
        return false;
    for (u32 i=0;i<ps.inputFormat.size();++i)
        if (ps.inputFormat[i] && vs.outputFormat[i]!=ps.inputFormat[i]) return false;
    return true;
}

namespace {
// HLSL shifts match compile_hlsl(). Keep the game's stage-specific slot
// ordering. Only the extra fragment bindings have a private descriptor set.
const Register *match(const Register &r,const Interface &base) {
    if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.binding<base.cb.size()) return &base.cb[r.binding];
    if (r.type==VK_DESCRIPTOR_TYPE_SAMPLER && r.binding>=224) {
        u32 index=r.binding-224;
        for (auto &b:base.bindings) if (b.type==VK_DESCRIPTOR_TYPE_SAMPLER && !index--) return &b;
    }
    if ((r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) &&
        r.binding>=32 && r.binding-32<base.t.size()) return &base.t[r.binding-32];
    return nullptr;
}
}

bool link_graphics(const GraphicsSource &shader,const Interface &base,u32 extraSet,
                   std::vector<u32> &words,u32 &usesExtra) {
    const auto &iface=shader.reflection;
    if (shader.words.size()<5 || !iface.stage || iface.stage!=base.stage || iface.complexIO) return false;
    if (iface.stage==VK_SHADER_STAGE_VERTEX_BIT)
        for (u32 i=0;i<iface.inputFormat.size();++i)
            if (iface.inputFormat[i] && iface.inputFormat[i]!=base.inputFormat[i]) return false;
    struct Destination {u32 set,binding,seen{};};
    std::map<u32,Destination> slots;
    for (auto &r:iface.bindings) {
        if (r.set || r.descriptors!=1) return false;
        if (iface.stage==VK_SHADER_STAGE_FRAGMENT_BIT && extraSet) {
            if (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.binding==15 && r.size==4096) {
                slots[r.id]={extraSet,0};usesExtra|=1;continue;
            }
            if (r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && r.sampled2D && !r.uintImage &&
                r.binding>=132 && r.binding<=134) {
                slots[r.id]={extraSet,r.binding-131};usesExtra|=1u<<(r.binding-131);continue;
            }
        }
        auto original=match(r,base);
        if (!original || original->type!=r.type || original->descriptors!=1 ||
            original->uintImage!=r.uintImage || original->sampled2D!=r.sampled2D ||
            (r.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && !r.sampled2D) ||
            (r.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && (!r.stride || r.stride!=original->stride ||
                (original->readOnly && !r.readOnly))) ||
            (r.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && r.size>original->size)) return false;
        slots[r.id]={original->set,original->binding};
    }
    words=shader.words;
    for (size_t i=5;i<words.size();) {
        const auto n=words[i]>>16,op=words[i]&0xffff;
        if (!n || n>words.size()-i) return false;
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
    return std::all_of(slots.begin(),slots.end(),[](auto &item){return item.second.seen==3;});
}
} // namespace ef
