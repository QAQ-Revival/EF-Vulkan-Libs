#include "camera_fixture.h"
#include "fade_fixture.h"
#include "shader/camera_fade.h"
#include "shader/predicates.h"
#include "script/scripts.h"
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)){std::cerr<<"line "<<__LINE__<<": "<<#x<<"\n";return 1;}}while (0)

int main() {
    const std::filesystem::path root="fade-rule-case/Mods";
    std::filesystem::create_directories(root);
    fade_fixture::write(root,0x12345678);
    Scripts vm;
    vm.load(root);
    CHECK(vm.stats().fadeRules==1 && !vm.stats().unsupportedRegex && vm.shader_predicates().size()==1);
    const auto words=camera_fixture::depth_only();
    auto depth=reflect(words);
    CHECK(!depth.outputs && !match_declarations({},depth,vm.shader_predicates()).fade);
    depth.cameraFade=camera_fade_operand(words)!=0;
    auto match=match_declarations({},depth,vm.shader_predicates());
    CHECK(match.fade && match.fade->parameter==171*4+1 && match.fade->scope==FadeRule::Depth);
    for (u32 i=36;i<=38;++i) {
        Input in{0x12345678,3,30,1,i};
        in.fade=match.fade;
        auto result=vm.execute(in);
        CHECK(!result.failed && result.skip && result.draws.size()==1 && result.draws[0].noFade==(i==37));
    }
    auto invalid=[&](std::string_view from,std::string_view to) {
        std::string source=fade_fixture::rule;
        source.replace(source.find(from),from.size(),to);
        std::ofstream(root/"fade.ini")<<source;
        vm.load(root);
        return !vm.stats().fadeRules && vm.stats().unsupportedRegex==1;
    };
    CHECK(invalid("if_z","if_nz"));
    CHECK(invalid("171, 0","256, 0"));
    CHECK(invalid("982918","982919"));
    CHECK(invalid("endif","discard_z l(0)\\nendif"));

    std::ofstream(root/"fade.ini")<<R"ini([ShaderRegexOutline]
shader_model=ps_5_0
temps=control size sum
[ShaderRegexOutline.Pattern]
(?<header>dcl_input_ps\hconstant\hv\d+\.\w+\ndcl_output\ho0.xyzw\n)(?<func>lt.+\n)(?<discard>discard_nz\hr\d\.\w\n)
[ShaderRegexOutline.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
dcl_resource_texture2d (float,float,float,float) t78
[ShaderRegexOutline.Pattern.Replace]
${header}
${func}
ld_indexable(texture1d)(float,float,float,float) ${control}.xyzw, l(100, 0), t120.xyzw\n
if_z ${control}.x\n
${discard}
endif\n
ld_indexable(texture1d)(float,float,float,float) ${control}.xyzw, l(101, 0), t120.xyzw\n
if_nz ${control}.z\n
resinfo_indexable(texture2d)(float,float,float,float) ${size}.xyyy, l(0), t78.xyzw\n
add ${sum}.x, ${size}.x, ${size}.y\n
if_nz ${sum}.x\n
discard_z l(0)\n
endif\n
endif\n
[TextureOverrideBody]
hash=12345678
match_index_count=3
handling=skip
ps-t78=ref ResourceSurface
z101=1
drawindexed=3,0,0
z101=0
drawindexed=3,3,0
[ResourceSurface]
filename=mask.dds
)ini";
    std::ofstream(root/"mask.dds",std::ios::binary)<<"fixture";
    vm.load(root);
    CHECK(vm.stats().fadeRules==1 && vm.shader_predicates().size()==1);
    Input in{0x12345678,3};
    auto plain=vm.execute(in);
    CHECK(!plain.failed && plain.draws.size()==2);
    auto single=depth;
    single.outputs=1;single.color0=true;
    CHECK(!match_declarations({},single,vm.shader_predicates()).fade);
    single.flatInput=true;
    in.fade=match_declarations({},single,vm.shader_predicates()).fade;
    CHECK(in.fade && in.fade->maskSlot==78 && in.fade->maskSwitch==406);
    auto filtered=vm.execute(in);
    CHECK(!filtered.failed && filtered.skip && filtered.draws.size()==1 && filtered.draws[0].draw.first==3);
    auto predicate=vm.shader_predicates().front();
    auto accepts=[&]{return match_declarations({},single,{&predicate,1}).fade.has_value();};
    predicate.fade->scope=FadeRule::Volume;
    CHECK(!accepts());
    single.sampled3D=true;
    CHECK(accepts());
    predicate.fade->scope=FadeRule::Structured;
    CHECK(!accepts());
    single.t.push_back({0,2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,0,16});
    single.t.back().readOnly=true;
    single.fragCoord=single.linearXYZ=true;
    CHECK(accepts());
    single.cameraFade=false;
    CHECK(!accepts());
}
