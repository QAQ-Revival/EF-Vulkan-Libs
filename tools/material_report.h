#pragma once
#include "script/scripts.h"
#include <iomanip>
#include <iostream>

// Compare equivalent packets independently of register allocation. No GPU
// readback: this digest covers the draw ranges, texture metadata and colour
// controls, not the pixel contents of a generated texture.
struct MaterialReport {
    std::array<size_t,3> maps{};
    size_t nativeGlow{},legacyGlow{},cutouts{},legacyMasks{},rain{},discard{};
    ef::u32 digest{};

    void word(ef::u32 v) { digest=ef::crc32c(&v,sizeof(v),digest); }
    bool image(const ef::View &v) {
        if (!v.data || !v.data->image) {word(0);return false;}
        word(1);
        const auto &data=*v.data;
        const auto name=data.file.filename().u8string();
        digest=ef::crc32c(name.data(),name.size(),digest);
        digest=ef::crc32c(data.format.data(),data.format.size(),digest);
        word(data.width);word(data.height);word(data.mips);word(v.viewFormat);
        return true;
    }
    void add(const ef::Input &input,const ef::Packet &packet) {
        auto slot=[&](ef::u32 i)->const ef::View & {return packet.slots.get(ef::DrawSlots::PixelViews,i);};
        word(input.hash);word(input.first);
        word(packet.draw.count);word(packet.draw.first);word(ef::u32(packet.draw.base));
        word(packet.instances);word(packet.start);
        for (size_t i=0;i<maps.size();++i)
            if (input.materials[i]>=0) maps[i]+=image(slot(input.materials[i]));
        const bool native=packet.namedMaterial;
        if (input.rainSlot>=0) rain+=image(slot(native?input.rainSlot:74));
        if (input.discardSlot>=0) discard+=image(slot(native?input.discardSlot:73));
        const ef::View empty;
        if (image(native?packet.cutout:packet.params?slot(61):empty))
            ++(native?cutouts:legacyMasks);
        if (input.outputs==3 && image(packet.glow?packet.glow->texture:packet.params?slot(60):empty)) {
            ++(packet.glow?nativeGlow:legacyGlow);
            const float *values=packet.glow?packet.glow->shift.data():packet.params->data()+217*4;
            digest=ef::crc32c(values,4*sizeof(float),digest);
        }
    }
    void print() const {
        std::cout<<"Packet textures diffuse="<<maps[0]<<" lightmap="<<maps[1]<<" normal="<<maps[2]
                 <<" nativeGlow="<<nativeGlow<<" legacyGlow="<<legacyGlow
                 <<" cutout="<<cutouts<<" legacyMask="<<legacyMasks<<" rain="<<rain<<" discard="<<discard
                 <<" packetCRC="<<std::hex<<std::setw(8)<<std::setfill('0')<<digest<<std::dec<<'\n';
    }
};
