#include "script/redirect.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ef;
#define CHECK(x) do {if (!(x)) throw std::runtime_error(#x);} while (false)
struct Consumer final : RedirectBatch {
    unsigned called{},commits{};
    bool refuse{};
    std::shared_ptr<Data> color,depth;
    bool accept(const Input &in,const Output &normal,std::span<const TargetCommand> batch) noexcept override {
        ++called;
        if (in.hash==0x11223344) {
            if (batch.size()!=4 || normal.draws.size()!=2 || !normal.skip) return false;
            const auto &fill=batch[2],&layer=batch[3];
            if (batch[0].packet || batch[1].packet || !fill.packet || !layer.packet ||
                !fill.packet->nonIndexed || fill.depth || !fill.packet->graphics->target.viewport ||
                !fill.packet->graphics->target.uncached || fill.color.data->width!=2 || fill.color.data->height!=3 ||
                (*fill.packet->params)[4]!=2 || (*fill.packet->params)[5]!=3 ||
                layer.packet->nonIndexed || !layer.depth || layer.packet->draw.count!=6 ||
                layer.packet->draw.first!=3 || layer.color.data!=batch[0].color.data ||
                layer.depth.data!=batch[1].color.data || layer.color.data->width!=8 ||
                layer.packet->slots.get(DrawSlots::PixelViews,4).data!=fill.color.data) return false;
            for (const auto &entry:batch) if (entry.beforeDraw!=1) return false;
            if (refuse) return false;
            color=layer.color.data;depth=layer.depth.data;
        } else if (in.hash==0x11223345) {
            if (batch.size()!=1 || !batch[0].packet || batch[0].depth || !normal.draws.empty() ||
                batch[0].color.data->imageViewSerial || batch[0].color.original>=0 ||
                batch[0].packet->slots.get(DrawSlots::PixelViews,100).data!=color ||
                batch[0].packet->slots.get(DrawSlots::PixelViews,108).data!=depth ||
                !(*batch[0].packet->params)[8] || refuse) return false;
        } else return false;
        ++commits;
        return true;
    }
};
View image(std::string_view name) {
    if (name!="o0" && name!="o1" && name!="od") return {};
    const int i=name=="o0"?0:name=="o1"?1:8;
    auto data=std::make_shared<Data>();
    data->image=true;data->width=8;data->height=6;data->imageViewSerial=73+i;
    data->format=i==8?"dxgi40":"dxgi26";
    return {data,0,0,int16_t(400+i)};
}
void run() {
    const std::filesystem::path mods="redirect-case/Mods";
    std::filesystem::create_directories(mods);
    std::ofstream(mods/"test.ini")<<R"ini(namespace=Route
[Constants]
global $written=0
global $restored=0
global $copied=0
[ResourceColor]
format=R16G16B16A16_FLOAT
[ResourceDepth]
[ResourceScene]
[ResourceSmall]
format=R8G8_UNORM
width=2
height=3
[ResourceUI]
filename=icon.dds
[TextureOverrideCapture]
hash=11223344
match_index_count=12
handling=skip
drawindexed=3,0,0
$written=$written+1
ResourceScene=copy_desc o0
ResourceColor=copy_desc o0
ResourceDepth=copy_desc od
ResourceSmall=copy_desc o0
clear=ResourceColor
clear=ResourceDepth 0.0
run=CustomShaderFill
ps-t4=ref ResourceSmall
run=CustomShaderMesh
ps-t4=null
if o0 !== null && o1 !== null && od !== null && rt_width == 8 && rt_height == 6
    $restored=1
endif
drawindexed=3,9,0
[CustomShaderFill]
vs=fill.hlsl
ps=fill.hlsl
run=BuiltInCommandListUnbindAllRenderTargets
o0=set_viewport no_view_cache ResourceSmall
x1=rt_width
y1=rt_height
draw=3,0
[CustomShaderMesh]
run=BuiltInCommandListUnbindAllRenderTargets
o0=ref ResourceColor
od=ref ResourceDepth
if o1 === null && o0 !== null && od !== null
    drawindexed=6,3,0
endif
[TextureOverrideComposite]
hash=11223345
match_index_count=3
run=CustomShaderMix
$copied=$copied+1
[CustomShaderMix]
vs=screen.hlsl
ps=screen.hlsl
run=BuiltInCommandListUnbindAllRenderTargets
o0=set_viewport no_view_cache ResourceScene
ps-t100=ref ResourceColor
ps-t108=ref ResourceDepth
x2=1
draw=3,0
x2=0
ps-t100=null
ps-t108=null
[TextureOverrideFeedback]
hash=11223346
match_index_count=3
handling=skip
$written=77
ps-t0=ref ResourceColor
run=CustomShaderMesh
[TextureOverrideLateFailure]
hash=11223347
match_index_count=3
handling=skip
$written=99
run=CustomShaderMesh
run=CommandListNotDefined
[TextureOverrideWindow]
hash=11223348
match_index_count=3
handling=skip
run=CustomShaderOverlay
[TextureOverrideSecondary]
hash=11223349
match_index_count=3
handling=skip
run=CustomShaderNoSecondary
if o1 !== null
    drawindexed=3,0,0
endif
[CustomShaderNoSecondary]
o1=null
if o1 === null
    drawindexed=3,0,0
endif
[Present]
ps-t100=ResourceUI
run=CustomShaderFill
run=CustomShaderOverlay
[CustomShaderOverlay]
vs=ui.hlsl
ps=ui.hlsl
o0=set_viewport no_view_cache bb
if o0 !== null
    draw=4,0
endif
)ini";
    Scripts vm;
    vm.load(mods);
    CHECK(!vm.stats().invalid);
    auto value=[&](const std::string &name){return vm.value("$\\route\\"+name);};
    vm.present({.width=1280,.height=720});
    CHECK(vm.overlay().size()==1 && vm.overlay()[0].count==4);
    Input in{0x11223344,12};
    in.resolve=image;in.outputs=3;in.depth=true;in.targetWidth=8;in.targetHeight=6;
    auto retained=[](const Output &o){return o.matched && !o.skip && o.draws.empty();};
    CHECK(retained(vm.execute(in)) && value("written")==0);
    Consumer consumer;
    in.redirect=&consumer;consumer.refuse=true;
    CHECK(retained(vm.execute(in)) && !consumer.commits && value("written")==0 && value("restored")==0);
    consumer.refuse=false;
    auto out=vm.execute(in);
    CHECK(!out.failed && out.skip && out.draws.size()==2 && consumer.commits==1);
    CHECK(value("written")==1 && value("restored")==1);
    // Replacing the private layer and rejecting it must leave its old aliases live.
    consumer.refuse=true;
    CHECK(retained(vm.execute(in)) && value("written")==1);
    in.hash=0x11223345;in.count=3;in.outputs=1;in.depth=false;
    in.resolve=[](std::string_view n) {
        if (n!="o0") return View{};
        auto v=image(n);v.data->imageViewSerial=103;return v;
    };
    CHECK(retained(vm.execute(in)) && value("copied")==0);
    consumer.refuse=false;
    out=vm.execute(in);
    CHECK(!out.failed && !out.skip && out.draws.empty() && consumer.commits==2 && value("copied")==1);
    const auto calls=consumer.called;
    in.hash=0x11223346;
    CHECK(retained(vm.execute(in)) && value("written")==1 && consumer.called==calls);
    in.hash=0x11223347;
    out=vm.execute(in);
    CHECK(out.failed && retained(out) && value("written")==1 && consumer.called==calls);
    in.hash=0x11223348;
    CHECK(retained(vm.execute(in)) && consumer.called==calls);
    in.hash=0x11223349;in.outputs=3;in.resolve=image;
    out=vm.execute(in);
    CHECK(!out.failed && out.skip && out.draws.size()==2 && consumer.called==calls);
    CHECK(out.draws[0].graphics->target.secondaryMask && !out.draws[1].graphics);
    vm.present();
    CHECK(vm.overlay().size()==1 && vm.overlay()[0].count==4);
    std::cout<<"targets=restored viewport=2x3 original=8x6 commits=2 feedback=refused rollback=ok overlays=1\n";
}
}
int redirect_probe(const std::filesystem::path &source);
int wmain(int argc,wchar_t **argv) {
    try {
        if (argc==2) return redirect_probe(argv[1]);
        if (argc!=1) return 2;
        run();
        return 0;
    } catch (const std::exception &error) {std::cerr<<error.what()<<'\n';return 1;}
}
