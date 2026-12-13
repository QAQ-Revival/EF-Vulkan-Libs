#include "script/compiler/compiler.h"
#include "script/vm/machine.h"
#include "script/redirect.h"
#include <fstream>
#include <iostream>

#include "redirect_pixel.h"
#include <chrono>

using namespace ef;
// Optional integration test for an existing TTL directory. Compile its
// scripts in place but keep callers and test state in a separate directory.
int redirect_probe(const std::filesystem::path &source) {
    namespace fs=std::filesystem;
    auto root=fs::temp_directory_path()/("ef-redirect-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root)) return 2;
    struct Fixture {
        fs::path root;
        ~Fixture() {
            std::error_code ec;
            fs::remove(root/"Mods"/"call.ini",ec);
            fs::remove(root/"Mods",ec);
            fs::remove(root,ec);
        }
    } fixture{root};
    if (!fs::create_directory(root/"Mods")) return 2;
    std::ofstream(root/"Mods"/"call.ini")<<R"ini(
[TextureOverrideCapture]
hash=1234abcd
match_index_count=48
handling=skip
Resource\EFMITTL\Mask=ref ps-t0
Resource\EFMITTL\GlowPassMap=ref ps-t1
$\EFMITTL\mask_channel=3
$\EFMITTL\alpha=0.5
$\EFMITTL\count=27
$\EFMITTL\first=12
run=CommandList\EFMITTL\Draw
)ini";
    auto vm=std::make_unique<script::Machine>();
    auto &p=vm->program;
    script::Compiler(p).load(fs::absolute(source));
    if(p.stats.files!=1)return 2;
    script::Compiler(p).load(root/"Mods");
    vm->initialize(root);
    unsigned resources=0;
    for(auto &[_,l]:p.lists)if(l.graphics && l.graphics->target.route==TargetRoute::Resource)++resources;
    std::cout<<"resources="<<resources<<" invalid="<<p.stats.invalid<<" opaqueDefault="<<p.stats.opaqueTranslucency<<'\n';
    if (resources!=8 || p.stats.invalid || !p.translucency.composite) return 2;
    sample::Pixel trace;
    bool wrongDepth=false;
    auto run=[&](bool capture) {
        Input in{capture?0x1234abcdu:0u,capture?48u:0u};
        in.redirect=capture && !trace.enabled?nullptr:&trace;
        in.redirectAfterCopy=!capture;in.vertices=capture?0:3;in.outputs=capture?3u:1u;in.depth=capture;
        in.width=in.height=8;in.targetWidth=in.targetHeight=8;
        in.resolve=[&](std::string_view name)->View {
            const auto tex=capture && (name=="ps-t0" || name=="ps-t1");
            if(!capture && name=="ps-t0")name="od";
            if(!tex && name!="o0" && name!="od" && !(capture && name=="o1"))return {};
            const int slot=name=="o1"?1:name=="od"?8:0;
            auto data=std::make_shared<Data>();
            data->width=data->height=8;data->image=true;data->imageViewSerial=tex?41+(name=="ps-t1"):(capture||slot==8?20+slot:33);
            if (!capture && slot==8 && wrongDepth) ++data->imageViewSerial;
            data->format=tex?"dxgi99":slot==8?"dxgi40":capture?"dxgi26":"dxgi41";
            data->gamePixels=[](ImagePixels *){return false;};
            return View{data,0,0,int16_t(tex?192+(name=="ps-t1"):400+slot)};
        };
        auto out=vm->execute(in);
        if(out.failed)std::cerr<<"fault="<<out.reason.substr(0,80)<<'\n';
        return out;
    };
    auto value=[&](std::string field)->float & {return p.symbols[p.names.at("$\\efmittl\\"+field)].val;};
    value("vs_kind")=1;
    auto initial=run(true);
    if(initial.failed || !initial.skip || initial.draws.empty() || trace.layers)return 3;
    if(value("fallback")!=1 || !p.translucency.composite)return 13;
    trace.enabled=true;
    trace.reject=true;
    if(run(true).skip || value("layers") || trace.layers)return 4;
    trace.reject=false;
    if(!run(true).skip || value("layers")!=1 || trace.layers!=1)return 5;
    wrongDepth=true;
    if(run(false).matched || value("layers")!=1 || trace.composites)return 14;
    wrongDepth=false;
    trace.reject=true;
    run(false);
    if(value("layers")!=1 || trace.composites)return 6;
    trace.reject=false;
    if(!run(false).matched || run(false).matched)return 15;
    if(value("layers") || trace.composites!=1)return 7;
    constexpr sample::Color color{.53125f,.25f,.34375f,.625f};
    if(trace.output!=color)return 8;
    for(unsigned i=0;i<5;++i)if(!run(true).skip)return 9;
    if(trace.layers!=4 || value("layers")!=4 || trace.reused!=1)return 10;
    if(!run(false).matched)return 16;
    if(value("layers") || trace.composites!=2 || trace.filled!=2 || trace.cleared!=20 ||
       trace.stageDraws!=36 || trace.output[3]!=.625f)return 11;
    if(!run(true).skip || value("layers")!=1)return 17;
    trace.retire();
    if(run(false).matched || value("layers")!=1 || trace.composites!=2)return 18;
    vm->present_frame({});
    if(!vm->menu.empty() || value("fallback")!=1)return 12;
    std::cout<<"firstPixel=.53125,.25,.34375,.625 clears="<<trace.cleared<<" fills="<<trace.filled
        <<" indexed="<<trace.stageDraws<<" fourthLoads="<<trace.reused<<" composite="<<trace.composites
        <<" rejectedCaptureAndComposite=ok staleDepth=refused retired=refused presentDraws="<<vm->menu.size()<<"\n";
    return 0;
}
