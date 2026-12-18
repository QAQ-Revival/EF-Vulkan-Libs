#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed "<<__LINE__<<" "<<#x<<" "<<vm.diagnostics(3)<<"\n";return 1;}}while(0)
template<class T> T at(const View &v,u32 i) {
    T result{};
    const auto bytes=v.read();
    if (bytes.size()>=sizeof(T)*(i+1)) std::memcpy(&result,bytes.data()+sizeof(T)*i,sizeof(T));
    return result;
}

int main() {
    const auto dir=std::filesystem::path("script-clear-case/Mods");
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"test.ini")<<R"ini(
[ResourceWords]
type=RWBuffer
format=R32G32B32A32_UINT
array=3
[ResourceColor]
type=RWBuffer
format=R32G32B32A32_FLOAT
array=2
[ResourceHalf]
type=RWBuffer
format=R16G16B16A16_FLOAT
array=1
[ResourcePacked]
type=RWBuffer
format=R8G8B8A8_UNORM
array=1
[ResourceRows]
type=RWStructuredBuffer
stride=16
array=2
[ResourceView]
[ResourceIntegerAlias]
format=R32G32B32A32_UINT
[TextureOverrideClear]
hash=11220001
match_index_count=3
handling=skip
clear=ResourceWords 0xffffffff 0x01000001 3
clear=ResourceColor 0.125 0.5
clear=ResourceHalf 1 0.25 -2 5.9604645e-8
clear=ResourcePacked 1 0.5 -0.5 2
clear=ResourceRows int 19 20
vs-t1=ref ResourceWords
vs-t2=ref ResourceColor
vs-t3=ref ResourceHalf
vs-t4=ref ResourcePacked
vs-t5=ref ResourceRows
drawindexed=3,0,0
ResourceView=ref ResourceWords->Region(16,16)
clear=ResourceView 12 13 14 15
clear=ResourceColor int 0x3f800000
drawindexed=3,0,0
clear=ResourceWords
ResourceIntegerAlias=ref ResourceColor
clear=ResourceIntegerAlias 1 2 3 4
drawindexed=3,0,0
[TextureOverrideBad]
hash=11220002
match_index_count=3
handling=skip
vs-t1=ref ResourceRows
vs-t2=null
clear=vs-t[1:2] 42
[TextureOverrideCheck]
hash=11220003
match_index_count=3
handling=skip
vs-t1=ref ResourceRows
drawindexed=3,0,0
[ResourceLayer]
type=Texture2D
width=4
height=4
format=R16G16B16A16_FLOAT
[Present]
clear=ResourceLayer 1.25 0.5
)ini";
    Scripts vm;
    vm.load(dir);
    CHECK(!vm.stats().invalid && !vm.stats().privatePasses);
    const auto out=vm.execute({0x11220001,3});
    CHECK(!out.failed && out.skip && out.draws.size()==3);
    auto view=[&](u32 packet,u32 slot) {return out.draws[packet].slots.get(DrawSlots::VertexViews,slot);};
    for (u32 i=0;i<3;++i) {
        CHECK(at<u32>(view(0,1),i*4)==UINT32_MAX && at<u32>(view(0,1),i*4+1)==16777217);
        CHECK(at<u32>(view(0,1),i*4+3)==3);
        CHECK(at<u32>(view(1,1),i*4)==(i==1?12u:UINT32_MAX));
        CHECK(at<u32>(view(2,1),i*4+1)==0);
    }
    CHECK(view(2,1).data->zeroFrom==0 && at<u32>(view(1,1),7)==15);
    CHECK(at<float>(view(0,2),4)==.125f && at<float>(view(0,2),7)==.5f);
    CHECK(at<float>(view(1,2),7)==1.f);
    CHECK(at<u32>(view(2,2),7)==4);
    CHECK(at<uint16_t>(view(0,3),0)==0x3c00 && at<uint16_t>(view(0,3),1)==0x3400);
    CHECK(at<uint16_t>(view(0,3),2)==0xc000 && at<uint16_t>(view(0,3),3)==1);
    CHECK(at<u32>(view(0,4),0)==0xff0080ff && at<u32>(view(0,5),7)==19);
    const auto bad=vm.execute({0x11220002,3});
    CHECK(bad.failed && !bad.skip && bad.draws.empty());
    const auto check=vm.execute({0x11220003,3});
    CHECK(at<u32>(check.draws.at(0).slots.get(DrawSlots::VertexViews,1),0)==19);
    vm.present();
    CHECK(vm.overlay().size()==1 && !vm.overlay()[0].count);
    const auto &clear=vm.overlay()[0].clearColor;
    CHECK(clear[0]==1.25f && clear[1]==.5f && clear[3]==.5f);
    std::cout<<"Clear patterns: exact words, packed and half values, snapshots and range preflight passed\n";
}
