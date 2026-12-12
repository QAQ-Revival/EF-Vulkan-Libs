#include "shader.h"
#include <fstream>
#include <iostream>
#include <set>
int wmain(int argc,wchar_t **argv) {
    std::string error;
    auto test=[&](const std::string &src) {
        auto words=ef::compile_hlsl(src,VK_SHADER_STAGE_COMPUTE_BIT,error);
        if (words.empty()) {std::cerr << error.substr(0,180) << '\n';return false;}
        auto bindings=ef::reflect(words);
        for (auto &b:bindings.bindings) std::cout << b.binding << " (" << int(b.type) << ", " << b.stride << ") ";
        std::cout << '\n';
        return true;
    };
    const char *shader=R"(
        cbuffer Config : register(b0) { uint4 Start; }
        Texture1D<float4> IniParams : register(t120);
        StructuredBuffer<float4> Base : register(t0);
        RWStructuredBuffer<float4> Target : register(u0);
        [numthreads(1,1,1)]
        void main(uint3 id:SV_DispatchThreadID) { Target[id.x]=Base[Start.x]+IniParams[0]; }
    )";
    auto words=ef::compile_hlsl(shader,VK_SHADER_STAGE_COMPUTE_BIT,error);
    if(words.empty()){std::cerr<<error;return 1;}
    auto info=ef::reflect(words);
    std::set<unsigned> slots;
    for (auto &b:info.bindings) slots.insert(b.binding);
    if(slots!=std::set<unsigned>{0,15,32,192}) {test(shader);return 1;}
    if (argc==2) for(const auto &f:std::filesystem::directory_iterator(argv[1])) {
        if (f.path().extension()!=L".hlsl" || f.path().stem()==L"TextPrinter") continue;
        std::ifstream src(f.path());
        std::cout<<f.path().filename().string()<<' ';
        if (!test({std::istreambuf_iterator<char>(src),{}})) return 1;
    }
}
