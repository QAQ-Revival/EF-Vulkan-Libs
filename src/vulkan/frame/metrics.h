#pragma once
#include "efmi/rules.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <utility>

namespace ef::vk {
struct Timing {
    uint64_t ns{};
    struct Measure {
        Timing &t;
        std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
        ~Measure(){ t.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count(); }
    };
    double per(u32 n) {return double(std::exchange(ns,0ull))/(std::max(1u,n)*1e6);}
};

struct Metrics {
    std::atomic_uint64_t scripted{},fallback{};
    u32 patched{},patchFailed{};
    uint64_t painted{},menuRecordings{},menuReplays{};
    uint64_t hashBytes{},streamBytes{},constantBytes{},storageBytes{},lastCoreNs{},reusedZeros{};
    std::atomic_uint sampleStart{};
    u32 checkedWindows{},changedWindows{},unavailableWindows{};
    std::map<std::string,std::array<u32,2>> samples;
    struct KernelTime {uint64_t ns{};u32 calls{};};
    std::map<std::string,KernelTime> costs;
    std::unordered_map<std::string,u32> reasons;
    uint64_t cacheHits{},aliasBindings{},sharedConstants{};
    uint64_t setsBuilt{},setsReused{},effectsBuilt{},effectsReused{};
    uint64_t cutouts{},unavailableCutouts{},discardMaps{};
    uint64_t rainSamples{},rainMaps{},unavailableRain{};
    uint64_t nativeDraws{},emissions{},unavailableGlow{};
    Timing hashCost,scriptCost,bindCost,gpuCost,uiCost,menuCost;
    Timing lockWait,graphicsSetup,patchCost,textureHashCost;
    uint64_t textureHashBytes{},gameImagesRead{};
    uint64_t lockStalls{},longestLockNs{};
    std::atomic_uint64_t draws{}, tested{}, skipped{}, replaced{}, unavailable{}, presents{};
    std::atomic_uint64_t unmapped{};
};
} // namespace ef::vk
