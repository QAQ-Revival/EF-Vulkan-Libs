#pragma once
#include "shader/camera_fade.h"
#include "shader/predicates.h"
#include "script/scripts.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>

namespace ef::audit {
// Offline compatibility fixtures only. Bridge cache entries can contain
// already patched code. They must never be used to create game pipelines.
inline std::vector<u32> bridge_sample(const std::filesystem::path &file) {
    struct Header {
        u32 magic,version;
        uint64_t keys[5];
        u32 stage,params,outcome,entry,words,sets,declarations,names;
        uint64_t checksum;
    } h{};
    std::ifstream in(file,std::ios::binary|std::ios::ate);
    if (!in) return {};
    const auto size=uint64_t(in.tellg());
    if (size<sizeof(h) || size>32ull*1024*1024) return {};
    in.seekg(0);
    if (!in.read(reinterpret_cast<char *>(&h),sizeof(h)) || h.magic!=0x5650535a || h.version!=1 || !h.words) return {};
    const auto length=uint64_t(h.entry)+4ull*h.words+4ull*h.sets+8ull*h.declarations+h.names;
    if (length+sizeof(h)!=size) return {};
    Bytes payload(length);
    if (!in.read(reinterpret_cast<char *>(payload.data()),length)) return {};
    uint64_t checksum=0xcbf29ce484222325;
    for (auto b:payload) checksum=(checksum^b)*0x100000001b3ull;
    if (h.checksum!=checksum) return {};
    std::vector<u32> words(h.words);
    std::memcpy(words.data(),payload.data()+h.entry,h.words*4ull);
    if (words.front()!=0x07230203) return {};
    return words;
}

inline int shader_report(const std::filesystem::path &mods) {
    Scripts vm;
    vm.load(mods);
    for (const auto &issue:vm.shader_issues())
        std::cout<<"Unsupported "<<issue.name<<" ("<<issue.reason<<")\n";
    std::cout<<"Converted DXBC masks="<<vm.stats().maskRules<<" fade="<<vm.stats().fadeRules
             <<" single="<<vm.stats().singleRules<<" material="<<vm.stats().materialRules
             <<" normal="<<vm.stats().normalRules<<" shaderOverrides="<<vm.stats().shaderOverrides
             <<" shaderConflicts="<<vm.stats().shaderConflicts
             <<" pipelinePredicates="<<vm.pipeline_predicates().size()
             <<" privatePasses="<<vm.stats().privatePasses<<"\n";
    const auto dir=mods.parent_path()/"ShaderCache";
    if (!std::filesystem::is_directory(dir)) {std::cerr<<"Missing ShaderCache\n";return 2;}
    size_t modules=0,vertices=0,skipped=0,matched=0,unknown=0,copies=0,fades=0,singles=0;
    std::map<std::string,size_t> hits;
    double ms=0;
    for (auto &file:std::filesystem::directory_iterator(dir)) {
        if (!file.path().native().ends_with(L"_spirv.bin") || !file.is_regular_file()) continue;
        auto words=bridge_sample(file.path());
        if (words.empty()) {++skipped;continue;}
        auto reflected=reflect(words);
        const bool vertex=reflected.stage==VK_SHADER_STAGE_VERTEX_BIT;
        if (!vertex && reflected.stage!=VK_SHADER_STAGE_FRAGMENT_BIT) continue;
        ++modules;
        if (vertex) ++vertices;
        if (!vertex && vm.stats().fadeRules && reflected.outputs<=1)
            reflected.cameraFade=camera_fade_operand(words)!=0;
        const auto start=std::chrono::steady_clock::now();
        std::vector<TextureSample> samples;
        if (!vertex && !reflected.sampled.empty()) samples=direct_samples(words,reflected);
        if (!samples.empty() && !samples.back().channels) ++unknown;
        const Interface empty{};
        auto single=vm.stats().singleRules?single_shadow(words,reflected):ShadowSample{};
        auto actions=match_declarations(vertex?reflected:empty,vertex?empty:reflected,vm.shader_predicates(),samples,single,words);
        ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if (!actions.commands.empty() || actions.vertex || actions.pixel || actions.compositePoint || actions.fade) ++matched;
        if (actions.fade) ++fades;
        if (actions.single) ++singles;
        if (actions.compositePoint) ++copies;
        for (auto &action:actions.commands)
            for (auto &rule:vm.shader_predicates()) if (rule.commands.before==action.before) ++hits[rule.name];
    }
    std::cout<<"Active predicates="<<vm.stats().shaderPredicates<<" unsupported groups="<<vm.stats().unsupportedRegex
             <<" bridge modules="<<modules<<" empty or invalid="<<skipped<<" matched="<<matched
             <<" unknown sample widths="<<unknown<<" classification ms="<<ms<<"\n";
    std::cout<<"Bridge vertex modules="<<vertices<<" fragment modules="<<modules-vertices<<" copy candidates="<<copies
             <<" fade candidates="<<fades<<" single candidates="<<singles<<"\n";
    for (auto &[name,count]:hits) std::cout<<name<<" "<<count<<"\n";
    return modules?0:2;
}
} // namespace ef::audit
