#include "script.h"
#include "small_kernels.h"
#include "frame_clock.h"
#include <cstring>
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "Check failed at " << __LINE__ << ": " #x "\n"; return 1; } } while (0)

static ef::View allocate(size_t bytes) {
    ef::View v{std::make_shared<ef::Data>()};
    v.data->bytes=std::make_shared<ef::Bytes>(bytes);
    return v;
}
template<class T> T &word(ef::View &v, size_t i) {
    return reinterpret_cast<T *>(v.data->bytes->data())[i];
}
int main() {
    ef::MenuKey shortcut;
    shortcut.sample(true);shortcut.sample(false);
    CHECK(shortcut.consume() && !shortcut.consume());
    shortcut.sample(true);
    CHECK(shortcut.consume() && shortcut.consume() && !shortcut.pending);
    shortcut.sample(false);
    CHECK(!shortcut.consume());
    ef::FrameClock clock;
    clock.submission(1,1200,10);
    CHECK(clock.present(11));
    clock.drew=true;
    clock.submission(2,6,12);
    CHECK(!clock.present(13) && !clock.present(14));
    clock.submission(1,1100,16);
    CHECK(clock.present(17));
    CHECK(clock.marker(10,18) && !clock.marker(10,19) && !clock.present(20));
    CHECK(clock.marker(11,22));
    clock.drew=true;
    CHECK(clock.present(600));
    auto uv=allocate(16);
    uv.data->stride=8;
    word<unsigned>(uv,2)=42;
    auto padded=uv.repack(12);
    CHECK(padded.size()==24 && word<unsigned>(padded,2)==0 && word<unsigned>(padded,3)==42);
    CHECK(uv.repack(12).data==padded.data && *padded.repack(8).data->bytes==*uv.data->bytes);
    CHECK(uv.repack(20).size()==40);
    auto saved=uv.record(), copy=uv.copy();
    CHECK(saved.data==uv.record().data && saved.read().data()==uv.read().data());
    uv.write()[8]=17;
    CHECK(saved.read()[8]==42 && copy.read()[8]==42 && uv.repack(12).read()[12]==17);
    ef::Compute cs;
    cs.groups = {8,1,1};
    cs.uav[0] = allocate(1600*16);
    CHECK(ef::core_dispatch("MergedSkeleton_BoneDataInitializer.hlsl",cs));
    CHECK(word<float>(cs.uav[0],511*12+10)==1 && word<float>(cs.uav[0],511*12+11)==0);
    cs.cb[0] = allocate(256);
    cs.inputs[0] = allocate(1600*16);
    cs.inputs[1] = allocate(2);
    cs.inputs[1].data->stride=2;
    word<uint16_t>(cs.inputs[1],0)=1;
    word<unsigned>(cs.cb[0],20)=1536;
    word<unsigned>(cs.cb[0],21)=1548;
    word<float>(cs.inputs[0],1542*4)=5;
    word<float>(cs.inputs[0],1554*4)=7;
    cs.params={1,1,1,2,5,1536,12};
    CHECK(ef::core_dispatch("MergedSkeleton_BoneDataImporter_RollingBuffer.hlsl",cs));
    CHECK(word<float>(cs.uav[0],1539*4)==10 && word<float>(cs.uav[0],1551*4)==14);
    cs.uav[0]=allocate(256);
    cs.params={1650,0,0,12};
    word<unsigned>(cs.cb[0],21)=255;
    CHECK(ef::core_dispatch("MergedSkeleton_InstanceConfigOverrider_RollingBuffer.hlsl",cs));
    CHECK(word<unsigned>(cs.uav[0],20)==1650 && word<unsigned>(cs.uav[0],21)==255);
    cs.uav[0]=allocate(128*16);
    cs.cb[0]=allocate(128*16);
    cs.params={0,1,0,1,0,4,12};
    word<float>(cs.cb[0],1)=8;
    word<float>(cs.cb[0],2)=16;
    word<float>(cs.cb[0],12*4)=30;
    CHECK(ef::core_dispatch("MergedSkeleton_BoneDataImporter_ConstantBuffer.hlsl",cs));
    cs.params={1,0,0,12};
    CHECK(ef::core_dispatch("MergedSkeleton_InstanceConfigOverrider_ConstantBuffer.hlsl",cs));
    CHECK(word<float>(cs.uav[0],1)==8 && word<float>(cs.uav[0],16)==30);
    cs.groups={1,1,1};
    cs.params={0,.5f};
    cs.uav[3]=allocate(128*4);
    CHECK(ef::core_dispatch("SkapeKeySetter.hlsl",cs));
    cs.inputs[0]=allocate(35*16);
    cs.inputs[1]=allocate(4);
    cs.inputs[2]=allocate(6);
    cs.inputs[2].data->format="r16_float";
    word<uint16_t>(cs.inputs[2],0)=0x4000;
    word<uint16_t>(cs.inputs[2],1)=0xbc00;
    for(int j=0;j<3;++j){
        word<float>(cs.inputs[0],j)=100;
        word<float>(cs.inputs[0],4+j)=.01f;
    }
    for(int j=13;j<140;++j) word<unsigned>(cs.inputs[0],j)=1;
    cs.uav[0]=allocate(12);
    CHECK(ef::core_dispatch("ShapeKeyLoader.hlsl",cs));
    cs.inputs[1]=allocate(12);
    word<float>(cs.inputs[1],1)=1;
    cs.uav[2]=allocate(16);
    cs.params={0,1,3,4};
    CHECK(ef::core_dispatch("ShapeKeyDequantizer.hlsl",cs));
    CHECK(word<float>(cs.uav[2],0)==1 && word<float>(cs.uav[2],1)==.5f);
    cs.inputs[0]=cs.uav[2];
    cs.params={0,1,4,3};
    CHECK(ef::core_dispatch("ShapeKeyedPositionCopier.hlsl",cs));
    CHECK(word<float>(cs.uav[0],1)==.5f);
    // Two keys affect the same vertex after an earlier draw captured it.
    cs.inputs[0]=allocate(35*16);
    cs.inputs[1]=allocate(8);
    cs.inputs[2]=allocate(6*4);
    word<float>(cs.inputs[0],0)=1;
    word<unsigned>(cs.inputs[0],13)=1;
    for (int j=14;j<140;++j) word<unsigned>(cs.inputs[0],j)=2;
    word<float>(cs.inputs[2],0)=6;
    word<float>(cs.inputs[2],3)=8;
    word<float>(cs.uav[3],1)=1;
    cs.uav[0]=allocate(12);
    auto prior=cs.uav[0].record();
    auto weights=cs.uav[3].record();
    CHECK(ef::core_dispatch("ShapeKeyLoader.hlsl",cs));
    CHECK(word<unsigned>(cs.uav[0],0)==11 && word<unsigned>(prior,0)==0);
    CHECK(cs.uav[3].record().data==weights.data);
    cs.uav[0]=allocate(4);
    CHECK(!ef::core_dispatch("ShapeKeyedPositionCopier.hlsl",cs));
    cs.inputs[0]=allocate(1024*1024);
    cs.cb[0]=allocate(256);
    cs.uav[0]=allocate(256);
    word<unsigned>(cs.cb[0],20)=1536;
    word<float>(cs.inputs[0],1542*4)=4;
    cs.params={.75f,0,1};
    CHECK(ef::run_small(ef::SmallKernel::Face,cs));
    CHECK(word<float>(cs.uav[0],0)==3);
    word<float>(cs.cb[0],0)=4; word<float>(cs.cb[0],3)=9;
    word<float>(cs.cb[0],24)=8;
    CHECK(ef::run_small(ef::SmallKernel::Height,cs));
    CHECK(word<float>(cs.uav[0],0)==3 && word<float>(cs.uav[0],3)==9 && word<float>(cs.uav[0],24)==6);
    cs.cb[1]=allocate(82*16);
    cs.inputs[1]=allocate(32*6*16);
    cs.uav[6]=allocate(4*16);
    cs.uav[5]=allocate(40);
    cs.params={0,50,0,0,82};
    auto &owner=cs.inputs[1], &selection=cs.uav[6];
    auto morph=[&] {
        ef::Compute pass;
        pass.groups=cs.groups;
        pass.inputs[1]=selection;
        pass.uav[5]=cs.uav[5];
        return ef::run_small(ef::SmallKernel::SelectedMorph,pass);
    };
    const int last=31*6*4;
    word<float>(owner,last)=1;
    word<float>(owner,last+3)=50;
    word<float>(owner,last+4)=2;
    word<float>(owner,last+7)=1;
    word<float>(owner,last+19)=7;
    word<float>(cs.cb[0],3*4)=1;
    word<float>(cs.cb[1],44*4)=2;
    CHECK(ef::run_small(ef::SmallKernel::OwnerSelect,cs));
    CHECK(word<float>(selection,0)==1 && word<float>(selection,1)==1 && word<float>(selection,15)==7);
    CHECK(!morph());
    cs.params[1]=51;
    word<float>(cs.cb[0],9*4)=1;
    CHECK(ef::run_small(ef::SmallKernel::OwnerSelect,cs) && word<float>(selection,0)==0);
    CHECK(morph() && cs.uav[5].data->revision==0);
    word<float>(cs.cb[1],81*4)=2;
    CHECK(ef::run_small(ef::SmallKernel::OwnerSelect,cs) && word<float>(selection,0)==1);
    cs.cb[1]=allocate(45*16);
    word<float>(cs.cb[1],44*4)=2;
    cs.params[4]=45;
    word<float>(owner,last+7)=0;
    CHECK(ef::run_small(ef::SmallKernel::OwnerSelect,cs) && word<float>(selection,0)==1);
    CHECK(morph());
    cs.params[1]=52;
    CHECK(ef::run_small(ef::SmallKernel::OwnerSelect,cs) && word<float>(selection,15)==0);
    CHECK(ef::recognize_kernel("void main(){}")==ef::SmallKernel::None);
}
