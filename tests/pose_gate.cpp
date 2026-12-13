#include "vulkan/runtime_state.h"
#include "vulkan/draw/packet.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
using namespace ef::vk;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(2)<<"\n";return 1;}} while (0)

namespace {
View buffer(size_t n) {
    View result{std::make_shared<Data>()};
    result.data->stride=16;
    result.data->bytes=std::make_shared<Bytes>(n*16);
    return result;
}
void write(View &v,size_t pos,auto value) {
    std::memcpy(v.write().data()+pos,&value,sizeof(value));
}
template<class T> T get(const unsigned char *src,size_t offset) {
    T value;
    std::memcpy(&value,src+offset,sizeof(T));
    return value;
}
void VKAPI_CALL unused(VkCommandBuffer,VkBuffer,VkDeviceSize,u32,u32) {}
}
int main() {
    const std::filesystem::path dir="pose-gate-case/Mods";
    std::filesystem::create_directories(dir);
    auto manifest=[&](bool enabled) {
        std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,skeleton,pose-status"
            <<(enabled?",pose-dependencies,pose-pass":"")<<"\nentry=model.ini\n";
    };
    std::ofstream(dir/"model.efvk")<<R"(namespace=Test
[NativeSkeletonBody]
bones=3
instances=2
component=0,1,identity,identity
component=1,2,identity,identity
[TextureOverrideConsumer]
hash=12345670
handling=skip
skeleton=NativeSkeletonBody,0,0,first_index,0,vs-cb2,vs-t0
skeleton.require=1
vs-t0=ref skeleton.palette
vs-cb2=ref skeleton.config
drawindexed=3,4,-1
[TextureOverrideSupplier]
hash=12345671
skeleton.observe=NativeSkeletonBody,1,0,first_index,0,vs-cb2,vs-t0
[TextureOverrideInline]
hash=12345672
handling=skip
skeleton=NativeSkeletonBody,0,0,0,0,vs-cb3,constant
skeleton.require=1
vs-cb3=ref skeleton.config
drawindexed=3,0,0
[TextureOverrideSplit]
hash=12345673
skeleton.observe=NativeSkeletonBody,0,1,first_index,0,vs-cb2,vs-t0
[TextureOverrideScale]
hash=12345674
skeleton.observe=NativeSkeletonBody,1,1,first_index,0,vs-cb2,vs-t0,2
[TextureOverridePass]
hash=12345675
match_index_count=3
$id=skeleton.pass_id
)";
    Scripts vm;
    manifest(false);vm.load(dir);
    CHECK(vm.stats().fallbackPacks==1);
    manifest(true);vm.load(dir);
    CHECK(vm.stats().nativeEntries==1 && !vm.stats().invalid && vm.stats().features.poseDependencies);
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();
    api.CmdDrawIndexedIndirect=unused;
    VkCommandBuffer cmd=reinterpret_cast<VkCommandBuffer>(11);
    Bytes memory(1024*1024);
    auto &page=rt->recordings[cmd].pages.emplace_back();
    page.buffer=reinterpret_cast<VkBuffer>(12);
    page.ptr=memory.data();page.capacity=memory.size();
    auto config=buffer(16),mat=buffer(1580),inlinePose=buffer(10);
    auto call=[&](u32 kind,u32 slot,u32 mask,float value) {
        write(config,80,mask&1?1536u:0u);write(config,84,mask&2?1552u:1u);
        write(mat,1539*16,value);write(mat,1544*16,value+1);
        write(mat,1555*16,value+10);write(mat,1560*16,value+11);
        Input in{0x12345670+kind,3,slot};
        in.resolve=[&](std::string_view s){return s=="vs-t0"?mat:s=="vs-cb2"?config:inlinePose;};
        return vm.execute(in);
    };
    PoseGates pass;
    pass.begin(true);
    std::array<BatchDraw,2> batch{};
    for (auto &item:batch) {item.draw={3,4,-1};item.instances=1;}
    auto a=call(0,0,3,50),b=call(0,1,3,60);
    CHECK(a.poses && b.poses && a.draws.size()==1 && b.draws.size()==1);
    CHECK(a.poses->waits[0].ticket!=b.poses->waits[0].ticket);
    PoseUploads uploadsA(a.poses->waits),uploadsB(b.poses->waits);
    auto target=a.draws.front().slots.get(DrawSlots::VertexViews,0);
    auto va=uploadsA.bind(cmd,target,0,true);
    auto vb=uploadsB.bind(cmd,b.draws.front().slots.get(DrawSlots::VertexViews,0),0,true);
    CHECK(va && va->buffer && vb && vb->buffer && va->offset!=vb->offset);
    CHECK(uploadsA.bind(cmd,target,0,true)->offset==va->offset);
    CHECK(!uploadsA.arm(cmd,pass,{3,0,0,2,1},batch));
    auto ga=uploadsA.arm(cmd,pass,{3,0,0,2},batch);
    auto gb=uploadsB.arm(cmd,pass,{3,1,0,2},batch);
    CHECK(ga && gb);
    auto instances=[&](Bound g,u32 i){return get<u32>(page.ptr+g.offset,sizeof(VkDrawIndexedIndirectCommand)*i+4);};
    auto row=[&](Bound v,size_t r){return get<float>(page.ptr+v.offset,r*16);};
    CHECK(instances(*ga,0)==2 && !instances(*ga,1) && !instances(*ga,2));
    auto lateB=call(1,1,3,200);
    CHECK(lateB.poses && lateB.skip && lateB.draws.empty());
    pass.publish(*lateB.poses);
    CHECK(!instances(*gb,0) && instances(*gb,1) && instances(*gb,2) && instances(*ga,0)==2);
    CHECK(row(*vb,1557)==200 && row(*vb,1571)==211 && row(*va,1539)==0);
    auto first=call(1,0,1,100),second=call(1,0,2,300);
    CHECK(first.poses && second.poses);
    pass.publish(*first.poses);
    CHECK(instances(*ga,0)==2 && row(*va,1539)==100 && row(*va,1548)==0);
    pass.publish(*second.poses);
    CHECK(!instances(*ga,0) && instances(*ga,1)==1 && instances(*ga,2)==1);
    CHECK(row(*va,1536)==50 && row(*va,1544)==101 && row(*va,1548)==310 && row(*va,1553)==311);
    CHECK(get<float>(target.read().data(),1539*16)==0 && !call(0,0,3,50).poses);

    vm.present();
    CHECK(call(3,0,1,40).skip && call(1,0,3,35).skip);
    auto split=call(0,0,2,30);
    CHECK(split.skip && !split.poses && split.draws.size()==1);
    auto cb=split.draws[0].slots.get(DrawSlots::VertexConstants,2).read();
    CHECK(get<u32>(cb.data(),80)==1533 && get<u32>(cb.data(),84)==1542);
    CHECK(get<u32>(config.read().data(),80)==0 && get<u32>(config.read().data(),84)==1552);
    vm.present();
    CHECK(call(4,0,3,71).skip && !call(0,0,3,70).skip);
    vm.present();
    auto constant=call(2,0,3,22);
    CHECK(constant.poses && constant.draws.size()==1 && constant.poses->waits[0].missing==1);
    PoseUploads inlineUpload(constant.poses->waits);
    auto vi=inlineUpload.bind(cmd,constant.draws.front().slots.get(DrawSlots::VertexConstants,3),65536,true);
    CHECK(vi && vi->buffer && inlineUpload.arm(cmd,pass,{3,0,0,1},batch));
    auto supplier=call(1,0,1,444);
    CHECK(supplier.poses);
    pass.publish(*supplier.poses);
    CHECK(row(*vi,7)==444 && row(*vi,12)==445);
    vm.present();
    auto missing=call(0,0,3,10);
    vm.present();
    CHECK(missing.poses && !call(1,0,3,11).poses);
    vm.load(dir);
    CHECK(!call(1,0,3,12).poses && !vm.stats().errors);
    uint64_t serial=1ull<<44;
    PoseGates other;
    auto id=[&](PoseGates &p) {
        Input in{0x12345675,3};
        in.posePass=p.identity(serial);
        auto result=vm.execute(in);
        if (!result.matched || result.failed) return -1.f;
        return vm.value("$\\test\\id");
    };
    CHECK(id(other)==0 && id(pass)==1);
    other.begin(true);
    CHECK(id(other)==2 && id(pass)==1);
    pass.begin(true);
    CHECK(id(pass)==3 && id(other)==2);
    other.begin(false);
    CHECK(id(other)==0);
    vm.present();
    CHECK(id(pass)==1);
    rt=nullptr;
}
