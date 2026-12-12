#include "compiler.h"

namespace ef::script {
Instruction Compiler::material_command(SV key,string value) {
    if (key=="material") {
        if (value=="textures") return {Op::ApplyTextures};
        if (value=="clear") return {Op::ClearMaterial};
        if (value=="effects") return {Op::ApplyEffects};
        if (value=="clear-effects") return {Op::ClearEffects};
        if (value=="clear-textures") return {Op::ClearTextures};
        throw Fault{"unknown material operation"};
    }
    key.remove_prefix(SV("material.").size());
    constexpr SV parameters[]={"hue","saturation","value","intensity","mix"};
    for (Id i=0;i<std::size(parameters);++i) if (key==parameters[i]) {
        if (value.empty()) throw Fault{"missing material expression"};
        program.stats.features.glow=true;
        return {Op::GlowParameter,i,expression(value)};
    }
    take(value,"ref ");
    if (value!="null" && !value.starts_with("resource") && !value.starts_with("pool") &&
        !value.starts_with("ps-t")) throw Fault{"expected material texture"};
    const auto src=address(value);
    if (src.offset) throw Fault{"texture region"};
    if (key=="glow") {
        if (src.name) program.stats.features.glow=true;
        return {Op::GlowTexture,0,src.name,src.index};
    }
    if (key=="cutout") {
        if (src.name) program.stats.features.cutout=true;
        return {Op::CutoutTexture,0,src.name,src.index};
    }
    if (key=="rain") {
        if (src.name) program.stats.features.rain=true;
        return {Op::RainTexture,0,src.name,src.index};
    }
    constexpr SV roles[]={"diffuse","lightmap","normal"};
    for (Id i=0;i<std::size(roles);++i) if (key==roles[i]) return {Op::MaterialTexture,i,src.name,src.index};
    throw Fault{"unknown material texture"};
}
} // namespace ef::script
