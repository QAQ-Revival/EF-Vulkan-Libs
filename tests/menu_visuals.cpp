#include "script/scripts.h"
#include <cmath>
#include <fstream>
#include <iostream>
using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;}}while(0)
int main() {
    const auto mods=fs::path("menu-visual-case/Mods");
    fs::create_directories(mods);
    auto manifest=[&](const char *extra) {
        std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,menu"<<extra<<"\nentry=controls.ini\n";
    };
    std::ofstream(mods/"controls.efvk")<<R"(namespace=Layout
[Constants]
global $on=0
global $position=0
global $scroll=50
[NativeMenuClothes]
active=1
design=1000,500
toggle=f7
button=1,100,100,200,100,none,NativeActionFlip
offset=0,-$scroll
clip=0,100,500,300
tooltip=ResourceTip,50,410,400,40,0.25
panel=1,100,100,200,100,ResourceOn
offset=0,-$scroll
clip=0,100,500,300
visible_if=$on
slider=1,0,200,400,50,none,$position,0,1
enabled_if=$on
clip=100,200,200,50
button=1,0,600,300,100,none,NativeActionFlip
clip=0,0,1000,500
[NativeActionFlip]
cycle=$on,2
[ResourceOn]
filename=selected.dds
[ResourceTip]
filename=help.dds
)";
    Scripts vm;
    manifest("");vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    manifest(",menu-visuals");vm.load(mods);
    CHECK(!vm.stats().fallbackPacks && vm.stats().features.menuVisuals);
    Frame f;f.width=2000;f.height=1000;
    auto show=[&](float t,float x,float y,std::string key="") {
        f.cursorX=x;f.cursorY=y;f.time=t;
        f.pressed=[key](std::string_view n){return n==key;};
        vm.present(f);
    };
    auto near=[](float a,float b){return std::abs(a-b)<.00001f;};
    auto &items=vm.overlay();
    show(1,0,0,"f7");
    CHECK(items.size()==2 && items[1].params[6]==0);
    CHECK(near(items[0].params[1],.2f) && near(items[0].params[3],.1f));
    CHECK(items[0].params[9]==.5f && items[0].params[11]==.5f);
    show(1.1f,.15f,.15f,"lbutton");
    CHECK(!vm.value("$\\layout\\on")); // Hidden part above the clip.
    show(1.2f,.2f,.45f);
    show(1.3f,.2f,.45f,"lbutton");
    CHECK(!vm.value("$\\layout\\position"));
    show(2,.2f,.25f);show(2.1f,.2f,.25f);
    CHECK(items.size()==2);
    show(2.25f,.2f,.25f);
    CHECK(items.size()==3 && items.back().image.data->file.filename()=="help.dds");
    show(2.3f,.2f,.25f,"lbutton");
    CHECK(items.size()==3 && items[1].image.data->file.filename()=="selected.dds" && items[2].params[6]==1);
    show(2.4f,.12f,.45f);
    show(2.5f,.12f,.45f,"lbutton");
    CHECK(near(vm.value("$\\layout\\position"),.3f)); // Relative to the full slider.
    f.width=1000;f.height=500;
    show(2.6f,.12f,.45f);
    CHECK(near(items.back().params[8],.25f) && near(items.back().params[10],.5f));
    show(3,.2f,.25f,"lbutton");
    CHECK(items.size()==2 && items[1].params[6]==0 && !vm.stats().errors);
    std::ofstream(mods/"controls.efvk")<<R"(namespace=Layout
[Constants]
global $left=0.25
global $size=1
global $chosen=0
[NativeMenuScale]
active=1
design=500,500
toggle=f7
canvas=$left,0.1,$size*window_height/window_width,$size*0.8
tooltip_default=ResourceLegend,0,450,200,30
button=1,0,0,100,100,none,NativeActionPress
tooltip=ResourceTip,0,450,200,30,0
[NativeActionPress]
cycle=$chosen,2
[ResourceLegend]
filename=legend.dds
[ResourceTip]
filename=help.dds
)";
    vm.load(mods);
    auto &scaled=vm.overlay();
    show(4,0,0,"f7");
    CHECK(scaled.size()==2 && near(scaled[0].params[2],.1f));
    CHECK(scaled.back().image.data->file.filename()=="legend.dds");
    f.width=2000;
    show(4.1f,.28f,.2f);
    CHECK(scaled.size()==2 && near(scaled[0].params[2],.05f));
    CHECK(scaled.back().image.data->file.filename()=="help.dds");
    show(4.2f,.33f,.2f,"lbutton");
    CHECK(vm.value("$\\layout\\chosen")==0);
    show(4.3f,.28f,.2f);
    show(4.4f,.28f,.2f,"lbutton");
    CHECK(vm.value("$\\layout\\chosen")==1);
    std::ofstream(mods/"controls.efvk",std::ios::app)<<"\n[NativeMenuInvalid]\nactive=1\nvisible_if=1\n";
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    std::ofstream(mods/"controls.efvk")<<R"(namespace=Layout
[Constants]
global $icon_x=0.90
global $scale=0.25
global $active=1
global $character=1
[NativeMenuOpener]
active=$active
character=$character
design=540,880
canvas=0.1,0.05,$scale*window_height/window_width,$scale
screen_opener=$icon_x,0.58,0.045,0.08,ResourceOpen
panel=1,0,0,540,880,none
[ResourceOpen]
filename=open.dds
)";
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    manifest(",menu-visuals,screen-opener");
    vm.load(mods);
    CHECK(!vm.stats().fallbackPacks);
    auto &screen=vm.overlay();
    f.width=3840;f.height=2160;
    show(5,0,0);
    CHECK(screen.size()==1 && screen[0].image.data->file.filename()=="open.dds");
    CHECK(near(screen[0].params[0],.9f) && near(screen[0].params[2],.045f));
    show(5.1f,.11f,.2f,"lbutton");CHECK(screen[0].image.data);
    f.width=2560;f.height=1600;
    show(5.2f,.92f,.62f);
    CHECK(screen.size()==1 && screen[0].params[5]==1.f);
    show(5.3f,.92f,.62f,"lbutton");
    CHECK(screen.size()==1 && !screen[0].image.data && near(screen[0].params[0],.1f));
    CHECK(near(screen[0].params[2],.25f*1600/2560) && !vm.stats().errors);
}
