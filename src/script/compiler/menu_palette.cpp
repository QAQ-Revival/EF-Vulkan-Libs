#include "compiler.h"
#include <algorithm>

namespace ef::script {
namespace {
fs::path mod_root(fs::path dir) {
    while (dir.has_relative_path()) {
        if (lower(utf(dir.filename()))=="mods") return dir;
        dir=dir.parent_path();
    }
    return {};
}

fs::path checked(const fs::path &mods,const fs::path &path) {
    std::error_code ec;
    const auto root=fs::weakly_canonical(mods,ec);
    if (ec || root.empty()) return {};
    const auto target=fs::weakly_canonical(path,ec);
    return !ec && inside(root,target)?target:fs::path{};
}

void load_icons(PaletteBindings &p,const fs::path &mods) {
    // Only artwork is shared with legacy menus. Missing assets use the
    // corresponding procedural glyph without loading a menu or a shader file.
    constexpr const char *files[]={"LeftPanel.buf","ColorWheel.buf","ColorWheelBlack.buf","Cross.buf",
        "ColorWheelReset.buf","Monochrome.buf","Randomize.buf","ClearPage.buf","GlowTrack.png",
        "Slider.buf","ButtonBackground.buf","Selected1.buf"};
    static_assert(std::size(files)==unsigned(menu::PaletteIcon::Selected));
    for (size_t i=0;i<std::size(files);++i) {
        auto path=checked(mods,p.skin/files[i]);
        std::error_code ec;
        if (path.empty() || !fs::is_regular_file(path,ec)) continue;
        auto &data=p.icons[i].data;
        data=std::make_shared<Data>();
        data->file=path;data->image=true;
    }
}
}

Instruction Compiler::palette_command(bool draw,SV value,const fs::path &dir) {
    const auto parts=split(value);
    if (parts.empty() || parts.size()>(draw?2u:1u)) throw Fault{"expected palette namespace and optional artwork"};
    auto scope=lower(parts[0]);
    if (scope.empty() || scope.front()=='\\' || scope.back()=='\\' ||
        scope.find_first_of(" \t/[]:$")!=string::npos) throw Fault{"invalid palette namespace"};
    const auto id=program.intern("#palette\\"+scope);
    auto [entry,fresh]=program.palettes.try_emplace(id);
    auto &p=entry->second;
    if (fresh) {
        const auto prefix="\\"+scope+"\\";
        constexpr const char *names[]={"context","previous_context","active","main_x","main_y","main_w","main_h",
            "x","y","w","h","aspect","hval","sval","vval","gval","has_s","has_v","has_g","mode","drag",
            "clicked","held","changed","action","show_targets","count","selected","target_x","target_y"};
        static_assert(std::size(names)==PaletteBindings::Fields);
        for (size_t i=0;i<std::size(names);++i) p.ids[i]=program.intern("$"+prefix+names[i]);
        p.apply=program.intern("commandlist"+prefix+"apply");
        p.choose=program.intern("commandlist"+prefix+"choose");
        for (size_t i=0;i<p.targets.size();++i)
            p.targets[i]=program.intern("resource"+prefix+"target"+std::to_string(i));
    }
    if (draw) {
        auto mods=mod_root(dir);
        if (mods.empty()) throw Fault{"palette outside Mods"};
        fs::path path;
        if (parts.size()==2) {
            if (parts[1].empty()) throw Fault{"empty palette artwork path"};
            path=asset(mods,dir,parts[1]);
            if (path.empty() || checked(mods,path).empty()) throw Fault{"palette artwork outside Mods"};
        } else {
            path=mods/fs::path(L"\u6a21\u5757\u4f9d\u8d56")/"ModularPalette"/"resources";
            std::error_code ec;
            if (!fs::is_directory(path,ec)) path=mods/"UI"/"ModularPalette"/"resources";
        }
        if (!p.skin.empty() && p.skin!=path) throw Fault{"conflicting palette artwork"};
        if (p.skin.empty()) {p.skin=path;load_icons(p,mods);}
    }
    program.stats.features.menuPalette=true;
    return {Op::Palette,id,u32(draw)};
}
} // namespace ef::script
