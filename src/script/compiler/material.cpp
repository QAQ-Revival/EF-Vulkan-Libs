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
    if (key=="no_fade") {
        if (value.empty()) throw Fault{"missing fade control"};
        program.stats.features.cameraFade=true;
        return {Op::NoFade,expression(value)};
    }
    const bool active=key.starts_with(activePrefix);
    if (active) {
        program.stats.features.active=true;
        const auto field=key.substr(activePrefix.size());
        if (const auto index=applied_index(field);index>=0) {
            if (value.empty()) throw Fault{"missing active parameter"};
            return {Op::ActiveParameter,Id(index),expression(value)};
        }
        if (!texture_field(field) || field.starts_with(activePrefix)) throw Fault{"unknown active material texture"};
    }
    if (const auto index=parameter_index(key);index>=0) {
        if (value.empty()) throw Fault{"missing material expression"};
        program.stats.features.glow=true;
        return {Op::GlowParameter,Id(index),expression(value)};
    }
    take(value,"ref ");
    if (value!="null" && !value.starts_with("resource") && !value.starts_with("pool") &&
        !value.starts_with("ps-t") && !value.starts_with(materialPrefix)) throw Fault{"expected material texture"};
    const auto src=address(value);
    if (src.offset) throw Fault{"texture region"};
    const auto field=active?key.substr(activePrefix.size()):key;
    if (src.name) {
        if (field=="glow") program.stats.features.glow=true;
        if (field=="cutout") program.stats.features.cutout=true;
        if (field=="rain") program.stats.features.rain=true;
        if (field=="discard") program.stats.features.discard=true;
    } else if (field=="discard" && !active) {
        // An explicit null was already supported by material-state in 0.1.0.86.
        program.stats.features.state=true;
    }
    if (active) return {Op::ActiveTexture,program.intern(string(key)),src.name,src.index};
    if (key=="glow") return {Op::GlowTexture,0,src.name,src.index};
    if (key=="cutout") return {Op::CutoutTexture,0,src.name,src.index};
    if (key=="rain") return {Op::RainTexture,0,src.name,src.index};
    if (key=="discard") return {Op::DiscardTexture,0,src.name,src.index};
    if (const auto index=base_index(key);index>=0) return {Op::MaterialTexture,Id(index),src.name,src.index};
    throw Fault{"unknown material texture"};
}
} // namespace ef::script
