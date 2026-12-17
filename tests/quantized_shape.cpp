#include "script/scripts.h"
#include <array>
#include <bit>
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": " #x "\n";return 1;}} while(0)
struct Vertex {float x,y,z;u32 fields[3];};

int main() {
    const fs::path dir="quantized-shape-case/Mods";
    fs::create_directories(dir);
    const Vertex points[]={{1,2,3,{0x7fa12345,17,99}},{4,5,6,{0xffffffff,11,22}}};
    const uint16_t ids[]={0,0,0};
    const uint16_t offsets[]={0x3000,0xb600,0x3400,0x3000,0xb600,0x3400,0x3800,0x3800,0x3400};
    std::array<u32,8+2*132> cfg{};
    for (u32 i=0;i<3;++i) {
        cfg[i]=std::bit_cast<u32>(4.f);
        cfg[4+i]=std::bit_cast<u32>(.25f);
    }
    for (u32 i=1;i<128;++i) {cfg[12+i]=2;cfg[144+i]=1;}
    cfg[140]=2;
    auto write=[&](const char *name,const auto &v) {
        std::ofstream(dir/name,std::ios::binary).write(reinterpret_cast<const char *>(&v),sizeof(v));
    };
    write("base.buf",points);write("ids.buf",ids);
    write("config.buf",cfg);write("offsets.buf",offsets);
    Scripts vm;
    auto load=[&](const char *keys,bool capability=true) {
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,shape-keys"
            <<(capability?",quantized-shape-keys":"")<<"\nentry=body.ini\n";
        std::ofstream(dir/"body.efvk")<<R"([ResourceOriginal]
type=Buffer
stride=24
format=R32G32B32_FLOAT
filename=base.buf
[ResourceConfig]
type=Buffer
stride=16
format=R32G32B32A32_UINT
filename=config.buf
[ResourceIds]
type=Buffer
stride=2
format=R16_UINT
filename=ids.buf
[ResourceOffset]
type=Buffer
stride=2
format=R16_FLOAT
filename=offsets.buf
[ResourceOut]
[TextureOverrideShape]
hash=12345678
match_index_count=9
handling=skip
shape.quantized=ResourceOut,ResourceOriginal,ResourceConfig,ResourceIds,ResourceOffset,)"<<keys<<R"(
vb0=ref ResourceOut
vb3=ref ResourceOut
drawindexed=9,0,0
)";
        vm.load(dir);
        return vm.stats().nativeEntries==1 && vm.stats().fallbackPacks==0;
    };
    constexpr auto keys="0,first_instance,127,-0.5*first_instance";
    CHECK(!load(keys,false));
    CHECK(!load("127,1,127,2") && !load("-1,1") && !load("3"));
    CHECK(load(keys) && vm.stats().features.quantizedShape);
    Input in{0x12345678,9};
    auto rest=vm.execute(in);
    CHECK(!rest.failed && rest.draws.size()==1);
    auto original=rest.draws[0].slots.vb[0].read();
    CHECK(original.size()==sizeof(points) && !std::memcmp(original.data(),points,sizeof(points)));
    in.start=1;
    auto deformed=vm.execute(in);
    CHECK(!deformed.failed && deformed.draws.size()==1);
    auto &slots=deformed.draws[0].slots;
    CHECK(slots.vb[0].data==slots.vb[3].data && slots.vb[0].data->stride==24);
    auto bytes=slots.vb[0].read();
    const Vertex expected{.75f,.75f,3.5f,{0x7fa12345,17,99}};
    CHECK(bytes.size()==sizeof(points) && !std::memcmp(bytes.data(),&expected,sizeof(expected)));
    CHECK(!std::memcmp(bytes.data()+sizeof(Vertex),points+1,sizeof(Vertex)));
    CHECK(!std::memcmp(original.data(),points,sizeof(points)));
    vm.present();
    CHECK(!vm.execute(in).failed && vm.stats().shapeBuilds==2 && vm.stats().shapeReuses==1);
    in.start=0;
    CHECK(!vm.execute(in).failed && vm.stats().shapeBuilds==3 && !std::memcmp(bytes.data(),&expected,sizeof(expected)));
    cfg[145]=8;
    write("config.buf",cfg);
    CHECK(load(keys));
    in.start=1;
    auto invalid=vm.execute(in);
    CHECK(invalid.failed && !invalid.skip && invalid.draws.empty());
    std::cout<<"batches=2 repeatedIds=1 tieEven=1 signedWeight=1 stride=24 cached=1 invalid=original\n";
}
