#include "rig/skeleton.h"
#include <cstring>
#include <iostream>

namespace {
using namespace ef::rig;
using ef::Bytes;
using ef::View;
using ef::u32;
#define CHECK(x) do { if (!(x)) { std::cerr<<__func__<<":"<<__LINE__<<" " #x "\n";return false; } } while (0)

View buffer(size_t size) {
    View v{std::make_shared<ef::Data>()};
    v.data->bytes=std::make_shared<Bytes>(size);
    return v;
}
template<class T>
void put(const View &v,size_t offset,T value) {
    std::memcpy(v.write().data()+offset,&value,sizeof(value));
}
template<class T>
View table(std::initializer_list<T> values) {
    auto v=buffer(values.size()*sizeof(T));
    v.data->format=sizeof(T)==2?"r16_uint":"r32_uint";
    v.data->stride=sizeof(T);
    std::memcpy(v.write().data(),values.begin(),values.size()*sizeof(T));
    return v;
}
// Row r of the matrix stream holds 12 floats value+0..11.
void matrix(const View &v,u32 row,float value) {
    for (u32 i=0;i<12;++i) put(v,16*row+i*4,value+float(i));
}
bool matches(const View &v,u32 row,float value) {
    const auto b=v.read();
    if (b.size()<(size_t(row)+3)*16) return false;
    for (u32 i=0;i<12;++i) {
        float x;
        std::memcpy(&x,b.data()+16*row+4*i,4);
        if (x!=value+float(i)) return false;
    }
    return true;
}

// Four game bones. The record's offsets point three rows before each
// pose: current bone k is at row 1539+3k, previous bone k at 1555+3k.
Input input(u32 component,u32 lod) {
    Input in{};
    in.source=Source::Rolling;
    in.slot=0;
    in.component=component;
    in.lod=lod;
    in.config=buffer(256);
    put(in.config,80,1536u);
    put(in.config,84,1552u);
    in.matrices=buffer(1568*16);
    for (u32 bone=0;bone<4;++bone) {
        matrix(in.matrices,1539+3*bone,100.f*(bone+1));
        matrix(in.matrices,1555+3*bone,1000.f*(bone+1));
    }
    return in;
}

constexpr uint16_t keep=0xFFFF;
// Palette: 512 implicit bones (1536 rows), then 4 current and 4 previous bones.
constexpr u32 current=1536,previous=1548;

bool folded_within_a_component() {
    Skeleton rig;
    Layout layout{4,1};
    // LOD1 lacks bone 1. Its remap leaves 0 there; the fill reuses bone 0.
    layout.components.push_back({0,2,{View{},table<uint16_t>({3,0})},{},{View{},table<uint16_t>({keep,0})}});
    layout.components.push_back({2,2,{View{}}});
    CHECK(rig.reset(std::move(layout)));
    auto in=input(0,1);
    const auto pose=rig.update(in);
    CHECK(pose.status==Status::Imported && !pose.lateRows);
    CHECK(matches(rig.record(),current,400) && matches(rig.record(),current+3,400));
    CHECK(matches(rig.record(),previous,4000) && matches(rig.record(),previous+3,4000));
    // LOD0 is not filled.
    in.frame=1;in.lod=0;
    CHECK(rig.update(in).status==Status::Imported);
    CHECK(matches(rig.record(),current,100) && matches(rig.record(),current+3,200));
    return true;
}

bool borrowed_from_another_component() {
    Skeleton rig;
    Layout layout{4,1};
    layout.components.push_back({0,2,{View{}}});
    // At LOD1, bone 3 has no matrix of its own and follows bone 0.
    layout.components.push_back({2,2,{View{},table<u32>({1,2})},{},{View{},table<u32>({0xFFFFFFFFu,0})}});
    CHECK(rig.reset(std::move(layout)));
    // Supplier first: the borrowed rows are copied during the import.
    CHECK(rig.update(input(0,0)).status==Status::Imported);
    auto pose=rig.update(input(1,1));
    CHECK(pose.status==Status::Imported && !pose.lateRows);
    CHECK(matches(rig.record(),current+6,200) && matches(rig.record(),current+9,100));
    CHECK(matches(rig.record(),previous+9,1000));
    // Supplier later in the frame: reported late, then refreshed when it arrives.
    auto in=input(1,1);
    in.frame=1;
    for (u32 bone=0;bone<4;++bone) matrix(in.matrices,1539+3*bone,10.f*(bone+1));
    pose=rig.update(in);
    CHECK(pose.status==Status::Imported && pose.lateRows==2);
    CHECK(matches(rig.record(),current+9,30)); // The remap's own choice, until the supplier arrives.
    auto supplier=input(0,0);
    supplier.frame=1;
    for (u32 bone=0;bone<4;++bone) matrix(supplier.matrices,1539+3*bone,10.f*(bone+1));
    CHECK(rig.update(supplier).status==Status::Imported);
    CHECK(matches(rig.record(),current+9,10) && matches(rig.record(),current,10));
    // A different scale never mixes into the borrowed rows.
    in.frame=2;in.scale=2;
    CHECK(rig.update(in).lateRows==2);
    return true;
}

bool invalid_tables_are_rejected() {
    auto layout=[](View fill,u32 lods=2) {
        Layout l{4,1};
        Component c{0,2,{View{},View{}},{},{}};
        c.fills.resize(lods);
        c.fills[1]=std::move(fill);
        l.components.push_back(std::move(c));
        l.components.push_back({2,2,{View{}}});
        return l;
    };
    Skeleton rig;
    CHECK(rig.reset(layout(table<uint16_t>({keep,3}))));
    CHECK(!rig.reset(layout(table<uint16_t>({keep,4}))));     // Outside the skeleton.
    CHECK(!rig.reset(layout(table<uint16_t>({keep,1}))));     // Itself.
    CHECK(!rig.reset(layout(table<uint16_t>({1,0}))));        // A chain.
    CHECK(!rig.reset(layout(table<uint16_t>({keep}))));       // Too short.
    CHECK(!rig.reset(layout(table<uint16_t>({keep,3}),3)));   // Beyond the declared LODs.
    auto narrow=table<uint16_t>({keep,3});
    narrow.data->format="r8_uint";narrow.data->stride=1;
    CHECK(!rig.reset(layout(std::move(narrow))));
    return true;
}
}

int main() {
    if (!folded_within_a_component() || !borrowed_from_another_component() || !invalid_tables_are_rejected()) return 1;
    std::cout<<"LOD fill: same-component reuse folded, cross-component rows copied in either order, bad tables rejected\n";
    return 0;
}
