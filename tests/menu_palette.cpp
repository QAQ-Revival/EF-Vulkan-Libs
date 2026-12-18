#include "menu/palette.h"
#include "script/scripts.h"
#include <cmath>
#include <fstream>
#include <iostream>

using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(4)<<"\n";return 1;}}while(0)
static bool close(float a,float b){return std::abs(a-b)<0.00001f;}

int main() {
    Scripts vm;
    menu::Palette p;
    p.area={0,0,1,1};p.aspect=1;
    p.hasS=p.hasV=p.hasG=true;
    p.showTargets=true;p.count=4;
    CHECK(p.items().size()==18);
    for (int i=0;i<4;++i) {
        const float t=i*1.57079632679f;
        menu::Point point{.434f+.1f*std::cos(t),.412f+.1f*std::sin(t)};
        CHECK(p.edit(point,true,true)==0 && close(p.hue,i*.25f));
        const auto cursor=p.marker();
        CHECK(close(cursor.x,point.x) && close(cursor.y,point.y));
        CHECK(p.edit(point,false,false)==-1 && !p.drag);
    }
    CHECK(p.edit({.434f,.412f},true,true)==0 && close(p.hue,.75f) && !p.saturation);
    CHECK(p.edit({2,.412f},false,true)==0 && p.saturation==1);
    CHECK(p.edit({.81f,.3f},true,true)==-1 && p.mode==1);
    CHECK(p.edit({.434f,.412f},true,true)==0 && !p.value);
    CHECK(p.edit({.79f,.8f},true,true)==5);
    CHECK(p.edit({.78f,.5f},true,true)==2);
    CHECK(p.edit({.22f,.6f},true,true)==1);
    CHECK(p.edit({.3f,.84f},true,true)==0 && p.drag==2);
    CHECK(p.edit({-.1f,.84f},false,true)==0 && !p.glow);
    CHECK(p.edit({1.2f,.84f},false,true)==0 && p.glow==1);
    CHECK(p.edit({.9f,1.12f},true,true)==3 && p.selected==3);
    p.count=5;
    CHECK(!p.valid() && p.items().empty());

    const auto root=fs::absolute("palette-native-case/Mods"),dir=root/"Actor"/"Pack"/"Core";
    fs::create_directories(dir);
    auto setup=[&](bool enabled,const std::string &art) {
        std::ofstream(dir.parent_path()/"ef-vulkan.mod")<<"version=1\nrequires=base-textures"
            <<(enabled?",menu-palette":"")<<"\nentry=Core/Color.ini\n";
        std::ofstream(dir/"Color.efvk")<<R"ini(namespace=Test
[Constants]
global $actions=0
global $choice=-1
[Present]
post run=CommandListDraw
[CommandListDraw]
$\Own\Color\aspect=1
$\Own\Color\main_x=.6
$\Own\Color\main_y=.1
$\Own\Color\main_w=.4
$\Own\Color\main_h=.5
$\Own\Color\context=1
palette.layout=Own\Color
$left=$\Own\Color\x
$\Own\Color\x=0
$\Own\Color\y=0
$\Own\Color\w=.5
$\Own\Color\h=.5
$\Own\Color\count=2
$\Own\Color\show_targets=1
$\Own\Color\has_s=1
$\Own\Color\has_g=1
$\Own\Color\clicked=time==1
$\Own\Color\held=time>0
CommandList\Own\Color\Apply=ref CommandListApply
CommandList\Own\Color\Choose=ref CommandListChoose
palette.draw=Own\Color)ini"<<art<<R"ini(
[CommandListApply]
$actions=$actions+1
$operation=$\Own\Color\action
$hue=$\Own\Color\hval
[CommandListChoose]
$choice=$\Own\Color\selected
)ini";
    };
    setup(false,"");
    vm.load(root);CHECK(vm.stats().fallbackPacks==1);
    setup(true,",../../../../outside");
    vm.load(root);CHECK(vm.stats().fallbackPacks==1);
    setup(true,"");
    vm.load(root);
    CHECK(!vm.stats().invalid && vm.stats().nativeEntries==1 && vm.stats().features.menuPalette);
    auto present=[&](float t,float x,float y,bool focused=true) {
        Frame f{t,x*.5f,y*.5f,1920,1080};f.focused=focused;vm.present(f);
    };
    auto read=[&](std::string field){return vm.value("$\\test\\"+field);};
    present(1,.434f,.52f);
    CHECK(vm.overlay().size()==14 && !vm.stats().errors);
    CHECK(close(read("left"),.404f) && close(read("hue"),.25f) && read("actions")==1);
    CHECK(vm.overlay()[1].params[12]==2 && !vm.overlay()[1].image);
    present(2,.32f,.412f);
    CHECK(close(read("hue"),.5f) && read("actions")==2);
    present(2,.32f,.412f,false);
    present(2,.32f,.412f);
    CHECK(read("actions")==2);
    present(1,.81f,.8f);
    CHECK(read("operation")==5);
    present(1,.37f,1.18f);
    CHECK(read("choice")==1 && !vm.stats().errors);
    auto path=root/fs::path(L"\u6a21\u5757\u4f9d\u8d56")/"ModularPalette"/"resources";
    fs::create_directories(path);
    std::ofstream(path/"LeftPanel.buf")<<"icon";
    setup(true,",../../../"+std::string("\xe6\xa8\xa1\xe5\x9d\x97\xe4\xbe\x9d\xe8\xb5\x96")+"/ModularPalette/resources");
    vm.load(root);present(0,0,0);
    CHECK(vm.overlay().size()==14 && vm.overlay()[0].image.data && vm.overlay()[0].image.data->file==path/"LeftPanel.buf");
    std::cout<<"Palette: input, drag, focus loss, action bindings, visual fallback and UTF-8 artwork passed\n";
}
