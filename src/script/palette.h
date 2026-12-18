#pragma once
#include "efmi/resources.h"
#include "menu/palette.h"

namespace ef::script {
struct PaletteBindings {
    enum Field {
        Context,Previous,Active,MainX,MainY,MainW,MainH,X,Y,W,H,Aspect,Hue,Saturation,Value,Glow,
        HasS,HasV,HasG,Mode,Drag,Clicked,Held,Changed,Action,ShowTargets,Count,Selected,TargetX,TargetY,Fields
    };
    std::array<u32,Fields> ids{};
    u32 apply{},choose{};
    std::array<u32,4> targets{};
    std::array<View,unsigned(menu::PaletteIcon::Selected)> icons{};
    std::filesystem::path skin;
    u32 lastFrame{};
    bool editing{};
};
} // namespace ef::script
