#pragma once
#include "compute/kernels.h"
#include "vulkan/resources/images.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace ef::audit {
// Compare layout to the installed compute program by requesting its exact
// native format explicitly. This uses the same image and the Vulkan path.
inline int text_report(const std::filesystem::path &mods,Kernels &kernels) {
    const auto core=std::filesystem::absolute(mods).parent_path()/"Core"/"EFMI";
    const auto shader=core/"Shaders"/"TextPrinter.hlsl";
    View font{std::make_shared<Data>()};
    font.data->file=core/"Fonts"/"LiberationSans-Bold.dds";
    font.data->image=true;
    const auto image=kernels.image(font);
    if (!image || !image->glyphs) return 3;
    kernels.take_stats();
    auto buffer=[](size_t size,u32 stride) {
        View v{std::make_shared<Data>()};
        v.data->bytes=std::make_shared<Bytes>(size);
        v.data->stride=stride;
        return v;
    };
    const std::string messages[]={"a","line one\nline two","end\n","line one\r\nline two",
        "a short string with several spaces in it",std::string(64,'a'),std::string(145,'w'),
        "0123456789 !@#$%^&*() /\\-+[]{}?,.~"};
    size_t pairs=0,rows=0;
    float largest=0;
    for (const auto &text:messages) for (float align:{0.f,1.f,2.f}) for (float width:{0.075f,1.5f})
        for (float dpi:{96.f,180.f}) {
        Compute local{};
        local.groups={1,1,1};
        local.params[0]=3840;local.params[1]=2160;local.params[3]=dpi;
        local.inputs[100]=font;
        auto &source=local.inputs[113];
        source=buffer(text.size()+1,1);
        source.data->format="r8_uint";
        std::memcpy(source.write().data(),text.data(),text.size());
        auto &settings=local.inputs[114];
        settings=buffer(72,72);
        float options[18]{};
        options[2]=width;options[16]=align;options[17]=1.25f;
        std::memcpy(settings.write().data(),options,sizeof(options));
        auto device=local;
        device.inputs[100].viewFormat=uint16_t(dxgi_format(image->format));
        local.uav[0]=buffer(4096*16,16);
        device.uav[0]=buffer(4096*16,16);
        if (!kernels.execute(shader,local)) return 4;
        const auto cpu=kernels.take_stats();
        if (!kernels.execute(shader,device)) return 4;
        const auto gpu=kernels.take_stats();
        if (cpu.small!=1 || cpu.dispatches || cpu.readbackBytes || gpu.small || gpu.dispatches!=1) return 5;
        const auto a=local.uav[0].read(),b=device.uav[0].read();
        for (size_t i=0;i<a.size();i+=16) {
            float xy[2],ref[2];
            std::memcpy(xy,a.data()+i+8,8);
            std::memcpy(ref,b.data()+i+8,8);
            const auto delta=std::max(std::abs(xy[0]-ref[0]),std::abs(xy[1]-ref[1]));
            if (std::memcmp(a.data()+i,b.data()+i,8) || !(delta<0.00001f)) {
                std::cerr<<"Line mismatch case="<<pairs<<" row="<<i/16<<" local="<<xy[0]<<','<<xy[1]
                         <<" device="<<ref[0]<<','<<ref[1]<<'\n';
                return 6;
            }
            largest=std::max(largest,delta);
            ++rows;
        }
        ++pairs;
    }
    std::cout<<"Text layout pairs="<<pairs<<" rows="<<rows<<" maxError="<<largest<<'\n';
    return 0;
}
} // namespace ef::audit
