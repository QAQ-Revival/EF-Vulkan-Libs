#include "vulkan/runtime_state.h"
#include "vulkan/draw/packet.h"
#include <fstream>
#include <iostream>
#include <sstream>

#define CHECK(x) do { if (!(x)) {std::cerr<<"Line "<<__LINE__<<": " #x "\n";return 1;} } while (0)
int main() {
    using namespace ef::vk;
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();
    const fs::path mods="glow-report-case/Mods";
    fs::create_directories(mods);
    std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,glow\nentry=effect.ini\n";
    std::ofstream(mods/"effect.ini")<<"[TextureOverrideOld]\nhash=00000001\n";
    std::ofstream(mods/"effect.efvk")<<R"([TextureOverrideEffect]
hash=12345678
if first_instance == 1
handling=skip
drawindexed=3,0,0
endif
material.glow=ResourceLight
material=effects
if first_instance == 1
drawindexed=3,0,0
endif
if first_instance == 2
material.diffuse=ResourceLight
material=textures
endif
[ResourceLight]
filename=light.dds
)";
    rt->scripts.load(mods);
    CHECK(!rt->scripts.stats().fallbackPacks && rt->scripts.stats().features.glow);
    ef::Input input{0x12345678,3};
    input.outputs=3;
    auto result=rt->scripts.execute(input);
    CHECK(!result.failed && result.skip && result.draws.size()==1 && result.draws[0].glow);
    input.allowImplicitGlow=false;
    result=rt->scripts.execute(input);
    CHECK(!result.failed && result.matched && !result.skip && result.draws.empty());
    input.start=1;
    result=rt->scripts.execute(input);
    CHECK(!result.failed && result.skip && result.draws.size()==2);
    CHECK(!result.draws[0].glow && result.draws[1].glow);
    GraphicsPipeline layout;
    layout.ps.stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    layout.ps.outputs=3;layout.ps.color0=true;
    layout.ps.outputFormat[0]=VK_FORMAT_R32G32B32A32_SFLOAT;
    BatchDraw draw{};
    prepare_fx(nullptr,layout,input,result.draws[1],draw);
    CHECK(!draw.extra && !draw.pipeline && rt->metrics.unavailableGlow==1 && !rt->metrics.emissions);
    auto &misses=rt->metrics.glowMisses;
    auto report=[&] {std::ostringstream text;misses.append(text);return text.str();};
    CHECK(report().find("/no-uv0/1")!=std::string::npos && report().empty());
    input.start=2;input.pixelViews=1;input.materials[0]=0;
    result=rt->scripts.execute(input);
    CHECK(!result.failed && result.skip && result.draws.size()==1);
    CHECK(result.draws[0].slots.get(ef::DrawSlots::PixelViews,0).data);
    layout.ps.outputs=1;
    for (int i=0;i<10;++i) {
        input.hash=i;
        misses.note(input,layout,false,false,CutoutError::Pipeline);
    }
    input.hash=0;
    misses.note(input,layout,false,false,CutoutError::Pipeline);
    auto summary=report();
    CHECK(summary.find("/outputs/2")!=summary.npos && summary.find("glowOther=2")!=summary.npos);
    misses.note(input,layout,false,true,CutoutError::Pipeline);
    misses.note(input,layout,false,false,CutoutError::Texture);
    summary=report();
    CHECK(summary.find("mask-only/1")!=summary.npos && summary.find("texture/1")!=summary.npos);
    std::cout<<"implicit=original explicit=preserved secondary=tracked diffuse=preserved overflow=2\n";
}
