#pragma once
#include "controller.h"

namespace ef::menu {
enum class PaletteIcon : unsigned {
    Panel=1,Colour,Dark,Marker,Reset,Mode,Random,Clear,Track,Slider,Button,Selected,
    Target0,Target1,Target2,Target3
};
struct PaletteItem {
    PaletteIcon icon;
    Rect rect;
};
struct Palette {
    Rect area{};
    float aspect=1,hue{},saturation{},value{},glow{};
    bool hasS{},hasV{},hasG{},showTargets{};
    int count{},selected{},mode{},drag{};
    bool valid() const;
    // -1 leaves the model unchanged. 3 selects a colour target. The
    // remaining values are passed to the pack's Apply command.
    int edit(Point cursor,bool clicked,bool held);
    Point marker() const;
    std::vector<PaletteItem> items() const;
};
Rect palette_layout(Rect main,float aspect);
} // namespace ef::menu
