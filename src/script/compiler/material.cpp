#include "compiler.h"
#include "script/material_fields.h"

namespace ef::script {
Instruction Compiler::material_command(SV key,string value) {
    if (key=="material") {
        if (value=="textures") return {Op::ApplyTextures};
        if (value=="clear") return {Op::ClearMaterial};
        if (value=="effects") return {Op::ApplyEffects};
        if (value=="clear-effects") return {Op::ClearEffects};
        if (value=="clear-textures") return {Op::ClearTextures};
        if (value=="save" || value=="restore" || value=="save-active" || value=="restore-active") {
            program.stats.features.state=true;
            return {value.starts_with("save")?Op::SaveMaterial:Op::RestoreMaterial,Id(value.ends_with("-active"))};
        }
        throw Fault{"unknown material operation"};
    }
    key.remove_prefix(materialPrefix.size());
    if (const auto index=parameter_index(key);index>=0) {
        if (value.empty()) throw Fault{"missing material expression"};
        program.stats.features.glow=true;
        return {Op::GlowParameter,Id(index),expression(value)};
    }
    take(value,"ref ");
    // Some material lists clear the optional discard input despite never
    // supplying it. A non-null discard map still requires a distinct pass.
    if (key=="discard" && value=="null") {
        program.stats.features.state=true;
        return {Op::ClearDiscard};
    }
    if (value!="null" && !value.starts_with("resource") && !value.starts_with("pool") &&
        !value.starts_with("ps-t") && !value.starts_with(materialPrefix)) throw Fault{"expected material texture"};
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
    if (const auto index=base_index(key);index>=0) return {Op::MaterialTexture,Id(index),src.name,src.index};
    throw Fault{"unknown material texture"};
}
} // namespace ef::script
