#include "vulkan/draw/indirect.h"
#include "vulkan/hooks.h"
#include "vulkan/runtime_state.h"
#include <fstream>
#include <iostream>

#define CHECK(x) do {if (!(x)) {std::cerr<<"Failed at "<<__LINE__<<": "<<#x<<"\n";return 1;}} while(0)
using namespace ef::vk;
using ef::u32;
namespace {
unsigned forwarded{};
std::vector<u32> order;
VkDrawIndexedIndirectCommand recorded{};
void VKAPI_CALL direct(VkCommandBuffer,u32 count,u32 instances,u32 first,int base,u32 start) {
    recorded={count,instances,first,base,start};
    order.push_back(first);
}
void VKAPI_CALL vertices(VkCommandBuffer,u32,u32,u32 first,u32) {order.push_back(first);}
void VKAPI_CALL opaque(VkCommandBuffer,VkBuffer,VkDeviceSize offset,u32 n,u32 stride) {
    order.insert(order.end(),{u32(offset),n,stride});
}
void VKAPI_CALL original(VkCommandBuffer,VkBuffer,VkDeviceSize,VkBuffer,VkDeviceSize,u32,u32) {++forwarded;}
}
int main() {
    const auto buffer=reinterpret_cast<VkBuffer>(1);
    const auto cmd=reinterpret_cast<VkCommandBuffer>(2);
    const auto pipeline=reinterpret_cast<VkPipeline>(3);
    auto runtime=std::make_unique<Runtime>();
    rt=runtime.get();
    auto &r=rt->buffers[buffer];
    r.size=256;r.serial=3;r.indirect=true;
    auto &s=rt->commands[cmd];
    s.pipeline=pipeline;
    auto &vs=rt->pipelines[pipeline].vs;
    vs.stage=VK_SHADER_STAGE_VERTEX_BIT;
    auto bytes=std::make_shared<ef::Bytes>(48);
    const VkDrawIndexedIndirectCommand a{18,5,8,-9,7},b{6,3,9,1,11};
    std::memcpy(bytes->data(),&a,sizeof(a));
    std::memcpy(bytes->data()+24,&b,sizeof(b));
    const u32 amount=9;
    std::memcpy(bytes->data()+44,&amount,4);
    auto &writes=index_commands(s).writes;
    IndexWrite update{IndexWrite::Update,buffer,3,80,48};
    update.data=bytes;writes.push_back(update);
    const Bound base{buffer,80};
    IndirectDraws draws;
    u32 count=2;
    CHECK(IndirectDraws::read_count(writes,r,{buffer,124},count) && count==2);
    CHECK(draws.load(writes,r,base,count,24));
    CHECK(draws[0].indexCount==18 && draws[0].instanceCount==5 && draws[0].vertexOffset==-9);
    CHECK(draws[1].firstIndex==9 && draws[1].firstInstance==11);
    CHECK(draws.load(writes,r,base,1,0));
    CHECK(!draws.load(writes,r,base,2,0));
    CHECK(!draws.load(writes,r,{buffer,81},1,0));
    CHECK(!draws.load(writes,r,base,3,24));
    CHECK(!draws.load(writes,r,{buffer,UINT64_MAX-7},1,0));
    r.gpuWritable=true;
    CHECK(!draws.load(writes,r,base,1,0));
    r.gpuWritable=false;
    ++r.serial;
    CHECK(!draws.load(writes,r,base,1,0));
    --r.serial;
    track_meshes.store(true);
    vs.drawIndex=true;
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
    CHECK(forwarded==1 && rt->metrics.indirectDrawIndex==1);
    vs.drawIndex=false;
    writes.push_back({IndexWrite::Fill,buffer,3,104,4});
    CHECK(draws.load(writes,r,base,2,24));
    CHECK(draws[1].indexCount==0 && draws[1].instanceCount==3 && draws[0].vertexOffset==-9);
    writes.pop_back();
    for (auto kind:{IndexWrite::Copy,IndexWrite::Invalidate}) {
        writes.push_back({kind,buffer,3,104,4});
        CHECK(draws.load(writes,r,base,1,0));
        CHECK(!draws.load(writes,r,base,2,24));
        onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
        writes.pop_back();
    }
    CHECK(forwarded==3 && rt->metrics.indirectUnresolved==2);
    writes.clear();
    auto emit=[&](VkBuffer dst,u32 serial,size_t offset,size_t pos,size_t size) {
        IndexWrite write{IndexWrite::Update,dst,serial,offset,size};
        write.data=std::make_shared<ef::Bytes>(bytes->begin()+pos,bytes->begin()+pos+size);
        writes.push_back(std::move(write));
    };
    const auto staging=reinterpret_cast<VkBuffer>(4);
    emit(staging,6,0,0,12);
    emit(staging,6,12,12,8);
    writes.push_back({IndexWrite::Copy,buffer,3,80,20,staging,6,0});
    writes.push_back({IndexWrite::Fill,staging,6,0,20});
    emit(buffer,3,104,24,20); // the four padding bytes are intentionally unknown
    emit(buffer,3,124,44,4);
    CHECK(draws.load(writes,r,base,2,24));
    CHECK(draws[0].indexCount==18 && draws[0].vertexOffset==-9 && draws[1].firstInstance==11);
    writes[2].opaqueSource=true;
    CHECK(!draws.load(writes,r,base,2,24));
    writes[2].opaqueSource=false;
    writes[2].sourceSerial=7;
    CHECK(!draws.load(writes,r,base,1,0));
    writes[2].sourceSerial=6;
    writes.push_back({IndexWrite::Invalidate,buffer,3,96,4});
    CHECK(!draws.load(writes,r,base,1,0));
    emit(buffer,3,96,16,4);
    CHECK(draws.load(writes,r,base,1,0) && draws[0].firstInstance==7);
    writes.push_back({IndexWrite::Fill,buffer,3,124,4});
    writes.back().pattern=1;
    count=2;
    CHECK(IndirectDraws::read_count(writes,r,{buffer,124},count) && count==1);
    // The prefilter runs on the decoded arguments. The actual draw handler
    // has no active device in this fixture, so it forwards the exact values.
    const std::filesystem::path dir="indirect-case/Mods";
    std::filesystem::create_directories(dir);
    std::ofstream(dir/"match.ini")<<"[TextureOverrideActor]\nhash=aa112233\nmatch_index_count=18\n"
        "match_first_index=8\nmatch_first_vertex=-9\nmatch_instance_count=>=5\nmatch_first_instance=7\nhandling=skip\n";
    rt->scripts.load(dir);
    api.CmdDrawIndexed=direct;
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
    CHECK(forwarded==3 && rt->metrics.indirectDraws==1 && !std::memcmp(&recorded,&a,sizeof(a)));
    writes.push_back({IndexWrite::Fill,buffer,3,96,4});
    writes.back().pattern=8;
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
    CHECK(forwarded==4 && rt->metrics.indirectDraws==1);
    std::ofstream(dir/"ef-vulkan-hunting.ini")<<"[hunting]\nenabled=1\nvs=11\nps=22\ncount=18\n";
    vs.fingerprint=0x11;
    auto &ps=rt->pipelines[pipeline].ps;
    ps.stage=VK_SHADER_STAGE_FRAGMENT_BIT;ps.fingerprint=0x22;
    std::ostringstream log;
    auto &hunt=rt->hunting;
    hunt.configure(dir,log);
    hunt.advance(5,log,true,true,true);
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
    vs.drawIndex=true;
    writes.pop_back();
    writes.pop_back();
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
    CHECK(forwarded==6 && rt->metrics.indirectDraws==1);
    // Later recordings cannot borrow arguments from an earlier submission.
    writes.clear();
    CHECK(!draws.load(writes,r,base,1,0));
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,124,2,24);
    hunt.advance(6,log,true,false,false);
    const auto text=log.str();
    CHECK(forwarded==7 && text.find("frame=6 matches=2 records=2 dropped=0 unresolvedIndirect=1")!=text.npos);
    CHECK(text.find("suppressed=0 indirect=0 action=original preserved=draw-index")!=text.npos);
    CHECK(text.find("preserved=unmatched")!=text.npos && text.find("suppressed=1")==text.npos);
    // Two unresolved draws between known commands must keep their padded
    // stride and original offset. A known counter bounds the split.
    api.CmdDrawIndexedIndirect=opaque;
    order.clear();
    vs.drawIndex=false;
    emit(buffer,3,80,0,20);
    emit(buffer,3,152,24,20);
    writes.push_back({IndexWrite::Fill,buffer,3,184,4});
    writes.back().pattern=4;
    CHECK(!draws.load(writes,r,base,4,24));
    CHECK(draws.load(writes,r,base,4,24,true) && draws.opaque.count()==2);
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,184,6,24);
    CHECK(order==std::vector<u32>({8,104,2,24,9}) && forwarded==7);
    CHECK(rt->metrics.indirectMiss.partial==1 && rt->metrics.indirectMiss.preserved==2);
    order.clear();
    vs.drawIndex=true;
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,184,6,24);
    vs.drawIndex=false;
    onCmdDrawIndexedIndirectCount(original,cmd,buffer,80,buffer,192,6,24);
    r.gpuWritable=true;
    onCmdDrawIndexedIndirect(opaque,cmd,buffer,80,4,24);
    CHECK(order==std::vector<u32>({80,4,24}) && forwarded==9);
    CHECK(rt->metrics.indirectMiss.writable==1 && rt->metrics.indirectMiss.counter>=1);
    r.gpuWritable=false;
    order.clear();
    // Non-indexed, tightly packed, with an unknown leading command.
    std::ofstream(dir/"vertices.ini")<<"[TextureOverrideV]\nhash=aaaa2222\nmatch_vertex_count=3\nhandling=skip\n";
    rt->scripts.load(dir);
    rt->watchVertices=true;
    api.CmdDrawIndirect=opaque;
    api.CmdDraw=vertices;
    writes.clear();
    const VkDrawIndirectCommand vertex{3,2,42,1};
    std::memcpy(bytes->data(),&vertex,sizeof(vertex));
    emit(buffer,3,96,0,sizeof(vertex));
    onCmdDrawIndirect(opaque,cmd,buffer,80,2,16);
    CHECK(order==std::vector<u32>({80,1,16,42}));
    // The fixture has no active device, so known records reach the
    // direct stub. Opaque records may be omitted by an exact bare skip.
    auto hook=std::make_shared<ef::ShaderHooks>();
    hook->commands.push_back({7,0});
    hook->skipOnly=true;
    rt->pipelines.at(pipeline).overrides=hook;
    rt->watchShaderCommands=true;
    order.clear();
    onCmdDrawIndirect(opaque,cmd,buffer,80,2,16);
    CHECK(order==std::vector<u32>({42}) && rt->metrics.indirectMiss.shaderRecords==1);
    order.clear();
    vs.drawIndex=true;
    onCmdDrawIndirect(opaque,cmd,buffer,80,2,16);
    CHECK(order.empty() && rt->metrics.indirectMiss.shaderSkips==1);
    hook->skipOnly=false;
    onCmdDrawIndirect(opaque,cmd,buffer,80,2,16);
    CHECK(order==std::vector<u32>({80,2,16}));
    // Match the VM's global Mod switch on the path without a VM call.
    std::ofstream(dir/"switch.ini")<<"namespace=efmiv1\n[Constants]\nglobal $enable_mods=0\n";
    rt->scripts.load(dir);
    CHECK(rt->scripts.defined("$\\efmiv1\\enable_mods"));
    hook->skipOnly=true;
    order.clear();
    onCmdDrawIndirect(opaque,cmd,buffer,80,2,16);
    CHECK(order==std::vector<u32>({80,2,16}));
    std::ofstream(dir/"switch.ini")<<"namespace=efmiv1\n[Constants]\nglobal $enable_mods=1\n";
    return 0;
}
