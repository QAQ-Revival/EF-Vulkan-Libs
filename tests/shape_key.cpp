#include "efmi/shape_key.h"
#include "efmi/small_kernels.h"
#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>

using namespace ef;
namespace fs=std::filesystem;
#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)
namespace {
struct Vertex {float x,y,z;u32 packed;};
View buffer(float x,float y,float z) {
    auto data=std::make_shared<Data>();
    data->stride=16;
    data->bytes=std::make_shared<Bytes>(65*16);
    Vertex v{x,y,z,0xff812345};
    for (size_t i=0;i<65;i++) std::memcpy(data->bytes->data()+i*16,&v,16);
    return View{data};
}
Vertex vertex(const View &v,size_t index=0) {
    Vertex ret{};
    auto bytes=v.read();
    if (bytes.size()>=(index+1)*16) std::memcpy(&ret,bytes.data()+index*16,16);
    return ret;
}
}
int main() {
    auto a=buffer(2,4,8),b=buffer(10,8,6),c=buffer(-2,6,12),result=a.copy();
    CHECK(apply_shape_key(result,a,b,.5f));
    auto pinned=result.record();
    CHECK(apply_shape_key(result,a,c,-.25f));
    auto v=vertex(result,64);
    CHECK(v.x==7 && v.y==5.5f && v.z==6 && v.packed==0xff812345);
    CHECK(vertex(pinned).x==6 && vertex(a).x==2);
    auto version=result.data->revision;
    CHECK(!apply_shape_key(result,a,c,std::numeric_limits<float>::infinity()));
    auto shortView=c;shortView.length=16;
    CHECK(!apply_shape_key(result,a,shortView,.25f) && result.data->revision==version);
    CHECK(apply_shape_key(result,a,c,0) && result.data->revision==version);
    Compute cs;
    cs.inputs[50]=a;cs.inputs[51]=b;cs.uav[5]=a.copy();cs.params[352]=.5f;cs.groups={1,1,1};
    CHECK(run_small(SmallKernel::PositionDelta,cs));
    CHECK(vertex(cs.uav[5],63).x==6 && vertex(cs.uav[5],64).x==2);
    cs.inputs[51].data->stride=40;
    CHECK(!run_small(SmallKernel::PositionDelta,cs));
    cs.inputs[51].data->stride=16;

    auto mods=fs::path("shape-case/Mods"),dir=mods/"Local";
    fs::create_directories(dir);
    auto write=[&](std::string name,const View &src) {
        auto bytes=src.read();
        std::ofstream(dir/name,std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()),bytes.size());
    };
    write("a.buf",a);write("b.buf",b);write("c.buf",c);
    std::ofstream(dir/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,shape-keys\nentry=body.ini\n";
    std::ofstream(dir/"body.efvk")<<R"([ResourceA]
stride=16
filename=a.buf
[ResourceB]
stride=16
filename=b.buf
[ResourceC]
stride=16
filename=c.buf
[ResourceOut]
[TextureOverrideBody]
hash=12481248
match_index_count=3
handling=skip
shape=ResourceOut,ResourceA,ResourceB,0.5,ResourceC,-0.25*first_instance
vb0=ref ResourceOut
draw=from_caller
)";
    Scripts vm;
    vm.load(mods);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().features.shape && !vm.stats().invalid);
    Input in{0x12481248,3};
    auto original=vm.execute(in);
    CHECK(original.draws.size()==1 && vertex(original.draws[0].slots.vb[0]).x==6);
    auto same=vm.execute(in);
    CHECK(same.draws.size()==1 && vm.stats().shapeBuilds==1 && vm.stats().shapeReuses==1);
    in.start=1;
    auto altered=vm.execute(in);
    CHECK(altered.draws.size()==1 && vertex(altered.draws[0].slots.vb[0]).x==7);
    CHECK(vertex(original.draws[0].slots.vb[0]).x==6 && vm.stats().shapeBuilds==2);
    CHECK(!vm.stats().errors && !vm.stats().dispatches);
    return 0;
}
