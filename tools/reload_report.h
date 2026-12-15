#pragma once
#include "compute/kernels.h"
#include "script/reload.h"
#include <chrono>
#include <iostream>
#include <thread>

namespace ef::audit {
inline bool ready(ScriptReload &reload,const std::filesystem::path &mods) {
    auto status=reload.poll(mods,true);
    while (status==ScriptReload::Status::Working) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        status=reload.poll(mods,false);
    }
    return status==ScriptReload::Status::Ready;
}

// Read-only. Do not execute draws, save variables or load the game.
inline int reload_report(const std::filesystem::path &mods,Kernels &kernels) {
    using Clock=std::chrono::steady_clock;
    Scripts scripts;
    ScriptReload reload;
    for (unsigned i=0;i<2;++i) {
        auto start=Clock::now();
        ScriptReload::Build build;
        if (!i) {
            scripts.load(mods);
            build.shaders=scripts.compute_files();
        } else {
            if (!ready(reload,mods)) return 4;
            start=Clock::now();
            kernels.reload();
            if (!reload.activate(scripts,build)) return 4;
        }
        const auto count=build.shaders.size();
        auto warm=Clock::now();
        kernels.prewarm(std::move(build.shaders));
        kernels.finish_prewarm();
        auto end=Clock::now();
        auto stats=kernels.take_stats();
        std::cout<<(i?"Reload":"Initial")<<" scripts="<<scripts.stats().files<<" paths="<<count
                 <<" built="<<stats.precompiled<<" reused="<<stats.reloadHits
                 <<" background_ms="<<build.backgroundMs
                 <<" foreground_ms="<<std::chrono::duration<double,std::milli>(warm-start).count()
                 <<" warm_ms="<<std::chrono::duration<double,std::milli>(end-warm).count()<<'\n';
    }
    return 0;
}
}
