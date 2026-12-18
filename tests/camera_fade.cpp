#include "camera_fixture.h"
#include "shader/camera_fade.h"
#include "shader/patch.h"
#include "shader/predicates.h"
#include "script/scripts.h"
#include "vulkan/runtime_state.h"
#include "vulkan/draw/packet.h"
#include <fstream>
#include <iostream>
#include <spirv/unified1/spirv.h>

#define CHECK(x) do { if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;} } while(0)

namespace {
int visibility() {
    using namespace camera_fixture;
    using V=ef::VisibleShader;
    CHECK(ef::visible_shader(assemble()).words.empty()); // UV noise is not screen dither.
    auto text=screen_fixture();
    auto direct=ef::visible_shader(assemble(text));
    CHECK(direct.modes==V::Distance && !direct.words.empty() && !ef::camera_fade_operand(direct.words));
    CHECK(ef::visible_shader(direct.words).words.empty());
    auto mix=text;
    mix.replace(mix.find("%limit ="),mix.find("%floor =")-mix.find("%limit ="),R"(
%limit = OpFSub %f %one %first
%screen = OpLoad %v4 %position
%xy = OpVectorShuffle %v2 %screen %screen 0 1
)");
    mix.replace(mix.find("%cond ="),mix.find("OpStore %normal")-mix.find("%cond ="),R"(
%test = OpFOrdGreaterThan %bool %min %zero
%gate = OpSelect %f %test %one %zero
%base = OpFMul %f %second %limit
%alpha = OpFMul %f %base %gate
%result = OpCompositeInsert %v4 %alpha %white 3
OpStore %color %result
)");
    auto alpha=ef::visible_shader(assemble(mix));
    CHECK(alpha.modes==V::Opacity && !alpha.words.empty());
    CHECK(ef::visible_shader(alpha.words).words.empty());
    mix.replace(mix.find("%one %first"),11,"%one %d");
    CHECK(ef::visible_shader(assemble(mix)).words.empty());
    // A separate real alpha threshold and zero coverage must survive.
    auto hair=text;
    hair.insert(hair.find("%void ="),"OpDecorate %tex DescriptorSet 0\nOpDecorate %tex Binding 3\n");
    hair.insert(hair.find("%main ="),R"(
%image = OpTypeImage %f 2D 0 0 0 1 Unknown
%pair = OpTypeSampledImage %image
%ptr = OpTypePointer UniformConstant %pair
%tex = OpVariable %ptr UniformConstant
)");
    hair.insert(hair.find("%cmp ="),R"(
%sampled = OpLoad %pair %tex
%tap = OpImageSampleImplicitLod %v4 %sampled %coord
%a0 = OpCompositeExtract %f %tap 3
%scaled = OpFMul %f %a0 %second
%hard = OpFOrdLessThan %bool %scaled %first
OpSelectionMerge %kept None
OpBranchConditional %hard %reject %kept
%reject = OpLabel
OpKill
%kept = OpLabel
%root = OpExtInst %f %glsl Sqrt %scaled
)");
    hair.replace(hair.find("%cmp ="),hair.find("%cond =")-hair.find("%cmp ="),R"(
%cmp = OpFOrdGreaterThanEqual %bool %root %zero
%absolute = OpExtInst %f %glsl FAbs %n
%neg = OpFNegate %f %absolute
%sign = OpSelect %f %cmp %absolute %neg
%min = OpFSub %f %root %sign
)");
    auto raw=assemble(hair);
    auto fixed=ef::visible_shader(raw);
    CHECK(fixed.modes==V::Coverage && fixed.words.size()==raw.size());
    unsigned hard=0,zero=0,kills=0;
    for (size_t i=5;i<raw.size();i+=raw[i]>>16) {
        auto op=fixed.words[i]&65535;
        if (op==SpvOpFOrdLessThan) {
            CHECK(raw[i+3]==fixed.words[i+3] && raw[i+4]==fixed.words[i+4]);++hard;
        }
        if (op==SpvOpFOrdLessThanEqual) ++zero;
        if (op==SpvOpKill) ++kills;
    }
    CHECK(hard==1 && zero==1 && kills==2);
    hair.replace(hair.find("%tap 3"),6,"%tap 2");
    CHECK(ef::visible_shader(assemble(hair)).words.empty());
    return 0;
}
}

int main() {
    CHECK(!visibility());
    using namespace camera_fixture;
    auto changed=[](std::string from,std::string to) {
        auto code=source;
        code.replace(code.find(from),from.size(),to);
        return ef::camera_fade_operand(assemble(code));
    };
    auto words=assemble();
    auto edit=ef::camera_fade_operand(words);
    CHECK(edit && words[edit]!=words[edit+1]);
    words[edit]=words[edit+1];
    CHECK(!ef::camera_fade_operand(words));
    std::string error;
    for (auto mode:{ef::FragmentMode::Glow,ef::FragmentMode::Cutout,ef::FragmentMode::MaskedGlow})
        CHECK(!ef::material_fragment(words,1,mode,error).words.empty());
    CHECK(!changed("%min %zero","%d1 %zero"));
    CHECK(changed("OpStore %color", "OpSelectionMerge %exit None\nOpBranchConditional %cond %die %exit\n%die = OpLabel\nOpKill\n%exit = OpLabel\nOpStore %color"));
    CHECK(!changed("%state %i0 %i1","%state %i0 %i0"));
    CHECK(changed("%k %inner","%inner %k"));
    CHECK(!changed("52.9829178","52.98"));
    CHECK(!changed("0.00583715","0.0059"));
    CHECK(!changed("%limit %n","%limit %d"));
    CHECK(!changed("%min %zero","%d2 %zero"));
    CHECK(!changed("%min %zero","%min %one"));
    CHECK(!changed("%cmp %absolute %neg","%cmp %negative %neg"));
    CHECK(!changed("OpSelectionMerge","%also = OpLogicalNot %bool %cond\nOpSelectionMerge"));
    CHECK(!changed("OpKill","OpBranch %merge"));
    words.resize(words.size()-10);
    CHECK(!ef::camera_fade_operand(words));

    namespace fs=std::filesystem;
    const fs::path mods="camera-case/Mods";
    fs::create_directories(mods);
    const fs::path preference="camera-case/ef-vulkan-options.ini";
    fs::remove(preference);
    const auto legacy=mods/"switch.ini";
    std::ofstream(legacy)<<R"(namespace=RabbitFX
[Constants]
global $toggle=1
global $hits=0
[ShaderRegexMain]
filter_index=1
shader_model=ps_5_0
vk_material_textures=main diffuse=t70 when=y172
w172=$toggle
$hits=$hits+1
post $hits=$hits+1
)";
    std::ofstream(mods/"model.efvk")<<R"([TextureOverrideNative]
hash=11111111
match_index_count=3
handling=skip
material=textures
drawindexed=3,0,0
material=save-active
material.no_fade=0
drawindexed=3,3,0
material=restore-active
drawindexed=3,6,0
material.no_fade=first_instance
drawindexed=3,9,0
)";
    auto manifest=[&](const char *extra) {
        std::ofstream(mods/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,material-state"<<extra<<"\nentry=model.ini\n";
    };
    ef::Scripts vm;
    manifest("");
    vm.load(mods);
    CHECK(vm.stats().fallbackPacks==1);
    manifest(",camera-fade");
    vm.load(mods);
    CHECK(!vm.stats().fallbackPacks && !vm.stats().invalid && vm.stats().features.cameraFade);
    ef::Input input{0x11111111,3};
    input.pixelFilter=vm.material_filter(false);
    input.outputs=3;
    auto out=vm.execute(input);
    auto &p=out.draws;
    CHECK(!out.failed && out.nativeOnly && p.size()==4 && p[0].noFade && !p[1].noFade && p[2].noFade && !p[3].noFade);
    CHECK(vm.value("$\\rabbitfx\\hits")==0);
    // No external dependency. The preference now supplies the default. An
    // explicit zero and the independent expression keep their own values.
    std::ofstream(legacy).close();
    vm.load(mods);
    input.start=1;
    out=vm.execute(input);
    CHECK(!out.failed && p.size()==4 && p[0].noFade && !p[1].noFade && p[2].noFade && p[3].noFade);
    input.fadeFamily=false;
    out=vm.execute(input);
    CHECK(!out.failed && p.size()==4 && !p[0].noFade && !p[1].noFade && !p[2].noFade && p[3].noFade);
    input.fadeFamily=true;
    std::ofstream(preference)<<"[native]\nno_fade=off\n";
    vm.load(mods);
    CHECK(vm.options().valid && !vm.options().noFade);
    out=vm.execute(input);
    CHECK(!out.failed && p.size()==4 && !p[0].noFade && !p[1].noFade && !p[2].noFade && p[3].noFade);
    fs::remove(preference);

    // Only passes of the legacy rules' families take the default.
    ef::Interface pass;
    pass.stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    CHECK(!ef::fade_family(pass));
    pass.cameraFade=true;
    CHECK(ef::fade_family(pass));
    pass.outputs=1;
    CHECK(!ef::fade_family(pass));
    pass.cb.push_back({});pass.color0=pass.flatInput=true;
    CHECK(ef::fade_family(pass));
    pass.complexIO=true;
    CHECK(!ef::fade_family(pass));
    pass.complexIO=false;pass.outputs=3;
    CHECK(!ef::fade_family(pass));

    // The renderer makes the same choice per pipeline with no legacy rule
    // loaded. It proves the instance fade of a depth pass on first use.
    auto runtime=std::make_unique<ef::vk::Runtime>();
    ef::vk::rt=runtime.get();
    auto &scripts=ef::vk::rt->scripts;
    scripts.load(mods);
    CHECK(scripts.stats().nativeEntries==1 && !scripts.stats().fadeRules && scripts.options().noFade);
    auto pipeline=[](std::vector<uint32_t> code) {
        ef::vk::GraphicsPipeline result;
        result.ps=ef::reflect(code);
        result.pixelSource=std::make_shared<ef::vk::GraphicsShader>();
        result.pixelSource->original=std::move(code);
        return result;
    };
    auto covered=[](ef::vk::GraphicsPipeline &target,bool before) {
        ef::Input probe;
        probe.fadeFamily=before;
        ef::vk::bind_shader_commands(target,probe);
        return probe.fadeFamily;
    };
    auto depth=pipeline(depth_only());
    CHECK(!depth.ps.outputs && !depth.ps.cameraFade && covered(depth,false) && depth.ps.cameraFade);
    auto clipped=pipeline(ef::compile_hlsl("void main(float4 p:SV_Position){if (p.y<16) discard;}",
        VK_SHADER_STAGE_FRAGMENT_BIT,error,false));
    CHECK(!clipped.pixelSource->original.empty() && !clipped.ps.outputs && !covered(clipped,true));
    auto colour=pipeline(assemble());
    CHECK(colour.ps.outputs==3 && covered(colour,false));
    std::ofstream(preference)<<"[native]\nno_fade=off\n";
    scripts.load(mods);
    CHECK(!scripts.options().noFade && !covered(depth,false) && covered(clipped,true));
    fs::remove(preference);
    return 0;
}
