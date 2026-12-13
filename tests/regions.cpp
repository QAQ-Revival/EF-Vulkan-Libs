#include "script/scripts.h"
#include <cstring>
#include <fstream>
#include <iostream>
using namespace ef;
#define CHECK(x) do {if (!(x)) {std::cerr<<"line "<<__LINE__<<": "<<#x<<" "<<vm.diagnostics(5)<<"\n";return 1;}} while (0)

int main() {
    const std::filesystem::path root="region-case/Mods";
    std::filesystem::create_directories(root);
    std::ofstream(root/"buffers.ini")<<R"(namespace=Regions
[ResourceRecords]
type=StructuredBuffer
stride=8
array=2
data=R32_UINT 11 22 33 44
[ResourceTyped]
type=Buffer
format=R32_UINT
data=11 22 33 44
[ResourceSlice]
[ResourceAlias]
[ResourceTypedSlice]
[ResourceDesc]
stride=4
[TextureOverrideSlice]
hash=12345678
match_index_count=3
handling=skip
ResourceAlias=ref ResourceRecords
ResourceSlice=copy ResourceAlias->Region(8,64)
vb0=ref ResourceSlice
drawindexed=3,0,0
ResourceSlice=copy ResourceAlias->Region(4,8)
ResourceSlice=copy ResourceAlias->Region(0,4)
ResourceSlice=copy ResourceAlias->Region(16,8)
ResourceSlice=copy ResourceAlias->Region(-1,8)
ResourceSlice=copy ResourceAlias->Region(8,-1)
ResourceSlice=copy ResourceAlias->Region(0,0)
vb0=ref ResourceSlice
ResourceTypedSlice=copy ResourceTyped->Region(4,4)
vb1=ref ResourceTypedSlice
ResourceDesc=copy_desc ResourceRecords->Region(8,8)
vb2=ref ResourceDesc
drawindexed=3,0,0
ResourceSlice=copy ResourceAlias->Region(0,8)
vb0=ref ResourceSlice
drawindexed=3,0,0
ResourceSlice=null
vb0=ref ResourceSlice
drawindexed=3,0,0
)";
    Scripts vm;
    vm.load(root);
    auto result=vm.execute({0x12345678,3});
    CHECK(!result.failed && result.skip && result.draws.size()==4);
    auto stream=[&](size_t packet,size_t slot=0){return result.draws.at(packet).slots.vb.at(slot);};
    auto word=[](const View &v){u32 n{};auto bytes=v.read();if (bytes.size()>=4) std::memcpy(&n,bytes.data(),4);return n;};
    CHECK(stream(0).size()==8 && word(stream(0))==33);
    CHECK(stream(1).data==stream(0).data && stream(1).data->structured);
    CHECK(stream(1,1).size()==4 && word(stream(1,1))==22);
    CHECK(stream(1,2).size()==8 && !word(stream(1,2)));
    CHECK(stream(1,2).data->stride==4 && stream(1,2).data->sourceStride==8);
    CHECK(word(stream(2))==11 && stream(2).data!=stream(0).data);
    CHECK(!stream(3).data && !vm.stats().errors);
}
