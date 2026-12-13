#include "script/scripts.h"
#include "efmi/shape_key.h"
#include "efmi/small_kernels.h"
#include <cstring>
#include <fstream>
#include <iostream>

using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<"\n";return 1;}} while (0)
namespace {
struct Vertex {float x,y,z;u32 packed;};
template<class T,size_t N> View view(const T (&data)[N]) {
    View v{std::make_shared<Data>()};
    v.data->bytes=std::make_shared<Bytes>(sizeof(data));
    std::memcpy(v.data->bytes->data(),data,sizeof(data));
    v.data->stride=sizeof(T);
    return v;
}
Vertex read(const View &v,u32 i) {
    Vertex value{};
    auto bytes=v.read();
    if (bytes.size()>=(i+1)*16) std::memcpy(&value,bytes.data()+i*16,sizeof(value));
    return value;
}
}

int main(){
    Vertex vertices[]={{1,2,3,0x7fa12345},{4,5,6,0x80ff00aa},{7,8,9,0xffffffff}};
    Vertex targets[]={{11,12,13,0},{14,15,16,0}};
    u32 ids[]={1,UINT32_MAX,0};
    auto base=view(vertices),shape=view(targets),map=view(ids),out=base.copy();
    CHECK(apply_shape_key(out,base,shape,-.5f,SIZE_MAX,&map));
    CHECK(read(out,0).x==-5.5f && read(out,1).y==5 && read(out,2).z==7);
    for(u32 i=0;i<3;i++) CHECK(read(out,i).packed==vertices[i].packed);
    auto prior=out.record();
    auto rev=out.data->revision;
    CHECK(apply_shape_key(out,base,shape,0,SIZE_MAX,&map) && out.data->revision==rev);
    auto invalid=map.copy();
    std::memset(invalid.write().data()+8,127,4);
    CHECK(!apply_shape_key(out,base,shape,1,SIZE_MAX,&invalid) && out.data->revision==rev);
    auto shortMap=map;shortMap.length=8;
    CHECK(!apply_shape_key(out,base,shape,1,SIZE_MAX,&shortMap));
    CHECK(apply_shape_key(out,base,shape,1,2,&shortMap));
    CHECK(read(out,0).x==7.5f && read(out,2).z==7 && read(prior,0).x==-5.5f);

    Compute cs;
    cs.groups={1,1,1};cs.params[352]=1;
    cs.inputs[50]=base;cs.inputs[51]=shape;cs.inputs[52]=map;cs.uav[5]=base.copy();
    CHECK(run_small(SmallKernel::SparsePositionDelta,cs) && read(cs.uav[5],0).x==14);
    CHECK(read(cs.uav[5],1).x==4 && read(cs.uav[5],2).x==11);
    cs.inputs[52].data->format="r32_float";
    CHECK(!run_small(SmallKernel::SparsePositionDelta,cs));

    namespace fs=std::filesystem;
    const fs::path root="sparse-shape/Mods";
    fs::create_directories(root);
    std::ofstream(root/"base.buf",std::ios::binary).write((const char*)vertices,sizeof(vertices));
    std::ofstream(root/"target.buf",std::ios::binary).write((const char*)targets,sizeof(targets));
    auto manifest=[&](bool enabled) {
        std::ofstream(root/"ef-vulkan.mod")<<"version=1\nrequires=base-textures,shape-keys"
            <<(enabled?",sparse-shape-keys":"")<<"\nentry=body.ini\n";
    };
    std::ofstream(root/"body.efvk")<<R"([ResourceBase]
filename=base.buf
stride=16
[ResourceTarget]
filename=target.buf
stride=16
[ResourceIndices]
format=R32_UINT
stride=4
data=1 4294967295 0
[ResourceResult]
[TextureOverrideBody]
hash=12345678
match_index_count=3
handling=skip
if first_instance==2
    clear=ResourceIndices
endif
shape.sparse=ResourceResult,ResourceBase,ResourceTarget,ResourceIndices,-0.5
vb0=ref ResourceResult
draw=from_caller
)";
    Scripts vm;
    manifest(false);vm.load(root);
    CHECK(vm.stats().fallbackPacks==1 && !vm.stats().nativeEntries);
    manifest(true);vm.load(root);
    CHECK(vm.stats().nativeEntries==1 && vm.stats().features.sparseShape && !vm.stats().invalid);
    auto original=vm.execute({0x12345678,3});
    CHECK(!original.failed && original.draws.size()==1 && read(original.draws[0].slots.vb[0],0).x==-5.5f);
    CHECK(vm.execute({0x12345678,3}).draws.size()==1 && vm.stats().shapeReuses==1);
    auto changed=vm.execute({0x12345678,3,0,1,2});
    CHECK(changed.draws.size()==1 && read(changed.draws[0].slots.vb[0],0).x==-4);
    CHECK(read(original.draws[0].slots.vb[0],0).x==-5.5f && vm.stats().shapeBuilds==2 && !vm.stats().errors);
}
