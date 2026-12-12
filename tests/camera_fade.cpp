#include "camera_fixture.h"
#include "shader/camera_fade.h"
#include "shader/patch.h"
#include "script/scripts.h"
#include <fstream>
#include <iostream>

#define CHECK(x) do { if (!(x)) {std::cerr<<"Failure line "<<__LINE__<<": " #x "\n";return 1;} } while(0)

int main() {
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
    // No external dependency. Restore the default and enable the independent expression.
    std::ofstream(legacy).close();
    vm.load(mods);
    input.start=1;
    out=vm.execute(input);
    CHECK(!out.failed && p.size()==4 && !p[0].noFade && !p[1].noFade && !p[2].noFade && p[3].noFade);
}
