#pragma once
#include "compute/kernels.h"
#include "compute/file_version.h"
#include <cstring>
#include <fstream>

namespace reload_fixture {
inline bool verify(ef::Kernels &kernels) {
    namespace fs=std::filesystem;
    const auto root=fs::absolute("gpu-case");
    const auto main=root/"reload.hlsl",alias=root/"reload-alias.hlsl";
    for (auto &file:{main,alias})
        std::ofstream(file)<<"#include \"logic.hlsli\"\nRWStructuredBuffer<uint> outputBuffer : register(u0);\n"
                              "[numthreads(1,1,1)] void main() { outputBuffer[0]=newValue(); }\n";
    std::ofstream(root/"logic.hlsli")<<"#include \"constant.hlsli\"\nuint newValue(){return VALUE;}\n";
    auto change=[&](unsigned n) {std::ofstream(root/"constant.hlsli")<<"#define VALUE "<<n<<"u\n";};
    auto run=[&](unsigned expected) {
        ef::Compute cs{};
        cs.groups={1,1,1};
        auto &output=cs.uav[0];
        output.data=std::make_shared<ef::Data>();
        output.data->stride=4;
        output.data->bytes=std::make_shared<ef::Bytes>(4);
        if (!kernels.execute(main,cs)) return false;
        auto bytes=output.read();
        return bytes.size()==4 && !std::memcmp(bytes.data(),&expected,4);
    };
    kernels.finish_prewarm();
    // Pin a previous recording while reloading its texture. A script-only
    // reload can reuse the allocation. Changed bytes must get a new image.
    const auto path=root/"Mods"/"glow.dds";
    ef::View image{std::make_shared<ef::Data>()};
    image.data->file=path;
    auto original=kernels.image(image);
    if (!original) return false;
    const bool journaled=bool(ef::file_version(path));
    kernels.take_stats();
    kernels.reload();
    auto stable=kernels.image(image);
    auto stats=kernels.take_stats();
    if (!stable || (journaled && (stable!=original || stats.decoded || !stats.reusedImages))) return false;
    const auto before=fs::last_write_time(path);
    auto edit=std::fstream(path,std::ios::binary|std::ios::in|std::ios::out);
    edit.seekp(-1,std::ios::end);
    edit.put('\x73');
    edit.close();
    if (!edit) return false;
    fs::last_write_time(path,before);
    kernels.reload();
    auto changed=kernels.image(image);
    stats=kernels.take_stats();
    if (!changed || changed==stable || stats.decoded!=1 || (journaled && stats.changedImages!=1)) return false;
    change(37);
    if (!run(37) || kernels.take_stats().compiled!=1) return false;
    kernels.reload();
    kernels.prewarm({alias,main});
    kernels.finish_prewarm();
    if (!run(37)) return false;
    auto reused=kernels.take_stats();
    if (reused.precompiled || reused.compiled || reused.reloadHits!=1) return false;
    // Same path and source length. Only a nested include changed.
    change(41);
    kernels.reload();
    if (!run(41) || kernels.take_stats().compiled!=1) return false;
    kernels.reload();
    if (!run(41) || kernels.take_stats().reloadHits!=1) return false;
    // The unused version has now aged out.
    change(37);
    kernels.reload();
    return run(37) && kernels.take_stats().compiled==1;
}
}
