#include "script/scripts.h"
#include <fstream>
#include <iostream>
using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(2)<<"\n";return 1;}}while (0)
namespace {
constexpr auto program=R"ini(
[ShaderRegexSurface]
shader_model=ps_5_0
temps=scope dims gates
filter_index=305
$dx=$dx+1
post $after=$after+1
[ShaderRegexSurface.Pattern]
(?<header>dcl_resource_texture2d.+\ndcl_output\ho0.xyzw\ndcl_output\ho1.xyzw\n)(?<diffuse>(?<diffusehead>sample.*)t\d+(?<diffusetail>.*\n))(?<output>.*)
[ShaderRegexSurface.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
dcl_resource_texture2d (float,float,float,float) t87
[ShaderRegexSurface.Pattern.Replace]
${header}
ld_indexable(texture1d)(float,float,float,float) ${scope}.x, l(144, 0), t120.zzzz\n
ne ${scope}.x, ${scope}.x, l(0.000000)\n
resinfo_indexable(texture2d)(float,float,float,float) ${dims}.xyyy, l(0), t87.xyzw\n
and ${dims}.xyzw, ${dims}.xyzw, ${scope}.xxxx\n
add ${gates}.z, ${dims}.x, ${dims}.y\n
if_nz ${gates}.z\n
${diffusehead}t87${diffusetail}
else\n
${diffuse}
endif\n
${output}
[TextureOverrideSample]
hash=12345678
match_index_count=3
handling=skip
ps-t87=ref ResourceSurface
z144=1
drawindexed=3,0,0
z144=0
drawindexed=3,3,0
[ResourceSurface]
filename=sample.dds
)ini";
constexpr auto bridge=R"ini(
[ShaderRegexExplicit]
shader_model=ps_5_0
vk_material_textures=main diffuse=t87 when=z144
filter_index=305
$explicit=$explicit+1
post $after=$after+1
)ini";
}

int main() {
    const fs::path root="material-rule-case/Mods";
    fs::create_directories(root);
    std::ofstream(root/"sample.dds",std::ios::binary)<<"fixture";
    Scripts vm;
    auto load=[&](std::string code) {
        std::ofstream(root/"routing.ini")<<"namespace=surface\n"<<code;
        vm.load(root);
    };
    auto value=[&](std::string name){return vm.value("$\\surface\\"+name);};
    Input in{0x12345678,3};
    in.materials[0]=2;in.outputs=3;in.pixelViews=6;in.pixelFilter=305;
    for (bool explicitRoute:{false,true}) {
        load(std::string(program)+(explicitRoute?bridge:""));
        CHECK(!vm.stats().invalid && vm.stats().materialRules==1 && !vm.stats().unsupportedRegex);
        CHECK(vm.material_filter(false)==305 && vm.material_filter(true)==-1);
        auto result=vm.execute(in);
        CHECK(!result.failed && result.draws.size()==2 && result.skip);
        CHECK(result.draws[0].slots.get(DrawSlots::PixelViews,2).data &&
            !result.draws[1].slots.get(DrawSlots::PixelViews,2).data);
        CHECK(value("dx")==float(!explicitRoute) && value("explicit")==float(explicitRoute) && value("after")==1);
    }
    in.pixelViews=90;
    auto collision=vm.execute(in);
    CHECK(collision.draws.size()==2 && !collision.draws[0].slots.get(DrawSlots::PixelViews,2));
    auto invalid=[&](std::string from,std::string to) {
        std::string text=program;
        text.replace(text.find(from),from.size(),to);
        load(text);
        return vm.stats().unsupportedRegex==1 && !vm.stats().materialRules && vm.material_filter(false)==-1;
    };
    CHECK(invalid("head}t87","head}t88"));
    CHECK(invalid("if_nz","if_z"));
    CHECK(invalid("t120.zzzz","t120.zzyy"));
    CHECK(invalid("l(144, 0)","l(256, 0)"));
    CHECK(invalid("l(0.000000)","l(1.000000)"));
    CHECK(invalid("endif\\n","endif\\n\nmov o0.x, l(0)\\n"));
}
