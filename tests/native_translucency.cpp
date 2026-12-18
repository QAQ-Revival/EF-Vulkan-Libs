#include "script/scripts.h"
#include "shader/predicates.h"
#include <fstream>
#include <iostream>

using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<"\n";return 1;}}while(0)

int main() {
    const auto mods=fs::absolute("native-translucency-case/Mods");
    fs::create_directories(mods);
    Scripts vm;
    auto load=[&](const std::string &args,bool require=true) {
        std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures"
            <<(require?",translucent-draws":"")<<"\nentry=body.ini\n";
        std::ofstream(mods/"body.ini")<<"[TextureOverrideLegacy]\nhash=11223344\nhandling=skip\n";
        std::ofstream(mods/"body.efvk")<<R"ini([ResourceCoverage]
filename=coverage.dds
[TextureOverrideBody]
hash=11223344
handling=skip
$fade=0.25
drawindexed.translucent=3,0,0,0,ResourceCoverage,3,0
drawindexed.translucent=6,3,-1,1,ResourceCoverage,3,0
drawindexed.translucent=9,9,0,$fade*2
drawindexed.translucent=3,18,0,1
drawindexed.translucent=3,21,0,.4,ResourceAbsent,2,1
drawindexed.translucent=)ini"<<args<<"\ndrawindexed=6,30,0\n";
        vm.load(mods);
    };
    std::ofstream(mods/"coverage.dds")<<"fixture";
    Input draw{0x11223344,36};
    draw.depth=true;draw.outputs=3;draw.translucentLit=true;
    const std::string args="6,24,0,1.4,ResourceCoverage,0,1";
    load(args,false);
    CHECK(vm.stats().fallbackPacks==1 && vm.execute(draw).draws.empty());
    for (auto bad:{"3,0,0,1,ResourceCoverage,4,0","3,0,0,1,ResourceCoverage,0,2",
                   "3,0,0,1,ResourceCoverage","3,0,0,1,ps-t0,0,0","3,,0,1"}) {
        load(bad);
        CHECK(vm.stats().fallbackPacks==1 && !vm.stats().nativeTranslucency);
    }
    for (int i=0;i<2;++i) {
        load(args);
        CHECK(vm.stats().nativeTranslucency && !vm.stats().opaqueTranslucency);
        CHECK(vm.stats().nativeEntries==1 && !vm.stats().fallbackPacks && !vm.stats().shaderPredicates);
        auto result=vm.execute(draw);
        CHECK(result.skip && !result.failed && result.draws.size()==6);
        const auto &d=result.draws;
        CHECK(d[0].draw.count==6 && d[0].draw.first==3 && d[0].draw.base==-1);
        auto first=d[0].opacity,second=d[1].opacity,last=d[4].opacity;
        CHECK(first && first->alpha==1 && first->channel==3 && !first->invert && first->lit);
        CHECK(first->mask.data && first->mask.data->file.filename()=="coverage.dds");
        CHECK(second && second->alpha==.5f && !second->mask.data && !second->invert);
        CHECK(!d[2].opacity && !d[3].opacity && !d[5].opacity);
        CHECK(last && last->invert && last->channel==0 && last->alpha==1);
        auto shadow=draw;
        shadow.outputs=0;shadow.translucentLit=false;shadow.translucentShadow=true;
        const auto depth=vm.execute(shadow);
        CHECK(depth.skip && !depth.failed && depth.draws.size()==6);
        CHECK(depth.draws[0].opacity && !depth.draws[0].opacity->lit && depth.draws[0].opacity->channel==3);
        CHECK(depth.draws[1].opacity && depth.draws[1].opacity->alpha==.5f);
        CHECK(!depth.draws[2].opacity && !depth.draws[3].opacity && !depth.draws[5].opacity);
        for (int pass=0;pass<4;++pass) {
            auto other=draw;
            if (!pass) other.outputs=0;
            if (pass==1) other.outputs=31;
            if (pass==2) other.depth=false;
            if (pass==3) other.translucentLit=false;
            const auto plain=vm.execute(other);
            CHECK(plain.skip && !plain.failed && plain.draws.size()==6);
            for (const auto &packet:plain.draws) CHECK(!packet.opacity);
        }
        vm.present();
    }

    Interface vs{},ps{};
    vs.stage=VK_SHADER_STAGE_VERTEX_BIT;
    vs.instanceIndex=vs.position=true;
    vs.inputFormat[0]=VK_FORMAT_R32G32B32_SFLOAT;
    vs.cb.emplace_back().size=16;
    auto &bones=vs.t.emplace_back();
    bones.type=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;bones.readOnly=true;bones.stride=16;
    ps.stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    ps.outputs=3;ps.color0=ps.uv0=true;
    constexpr auto xy=VK_FORMAT_R32G32_SFLOAT,xyz=VK_FORMAT_R32G32B32_SFLOAT;
    constexpr auto xyzw=VK_FORMAT_R32G32B32A32_SFLOAT,x=VK_FORMAT_R32_UINT;
    vs.outputFormat={xy,xyz,xyz,xyzw,xyz,xyz,xyz,xyz,x};
    CHECK(translucent_lighting(vs,ps));
    vs.outputFormat={xy,xyz,xyz,xyzw,xyz,xyz,xyz,xyzw,xyz,x};
    CHECK(translucent_lighting(vs,ps));
    ps.uv0=false;CHECK(!translucent_lighting(vs,ps));
    ps.uv0=true;vs.instanceIndex=false;CHECK(!translucent_lighting(vs,ps));
    vs.instanceIndex=true;vs.outputFormat={xy,xyz,xyz,xyzw,xyz,xyz,x};
    CHECK(!translucent_lighting(vs,ps));
    vs.outputFormat={xy,xyz,xyz,xyz,xyz,x};
    vs.cb.resize(3);
    vs.cb[1].size=vs.cb[2].size=64;
    vs.cb[1].indexed=true;
    CHECK(!translucent_shadow(vs,ps));
    ps.outputs=0;
    CHECK(translucent_shadow(vs,ps));
    vs.cb[1].indexed=false;vs.cb[2].indexed=true;
    CHECK(!translucent_shadow(vs,ps));
}
