#pragma once
#include "vulkan/ttl/replay.h"
#include "shader/patch.h"
#include "ttl_images.h"
#include "replay_weather.h"

namespace ttl_test {
using namespace ef;
struct ReplayCode {
    std::vector<U> vertex,original,lit[2];
    ef::RainSample tap{};
    U fade{};
    ttl::MaskCode mask;
    ttl::Shaders compose;
    void compile() {
        constexpr auto text=R"hlsl(
cbuffer Transform : register(b0,space0) { float4 adjust; };
StructuredBuffer<float4> skeleton : register(t0,space0);
struct Out { float4 pos:SV_Position;float2 data:TEXCOORD0;};
Out main(float3 pos:POSITION,float2 uv:TEXCOORD0,uint4 bone:BLENDINDICES,uint instance:SV_InstanceID) {
    Out result;
    result.pos=float4(pos,1);
    float2 payload=float2(float(bone.x)*adjust.y+adjust.x,float(instance)*adjust.z+adjust.w);
    result.data=uv+payload*1024.0+skeleton[0].xy;
    return result;
}
)hlsl";
        std::string error;
        vertex=compile_hlsl(text,VK_SHADER_STAGE_VERTEX_BIT,error);
        original=weather();
        CHECK(!vertex.empty() && !original.empty());
        const auto vs=reflect(vertex);
        CHECK(vs.t.size()==1 && vs.t[0].type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER &&
              vs.t[0].readOnly && vs.t[0].stride==16);
        auto sample=rain_sample(original,reflect(original));
        CHECK(sample);
        tap=*sample;
        fade=camera_fade_operand(original);
        CHECK(fade);
        for (U i=0;i<2;++i) {
            auto words=original;
            if (i) words[fade]=words[fade+1];
            auto patched=material_fragment(words,2,FragmentMode::MaskedGlow,error,i?&tap:nullptr);
            CHECK(patched.matched && patched.mask && patched.glow);
            lit[i]=std::move(patched.words);
            CHECK(ttl::checkLit(lit[i])==ttl::ScreenUse::Independent);
        }
        CHECK(mask.compile(2,2,error) && compose.compile(error));
    }
};

constexpr Color backdrop{.125f,.25f,.375f,.625f};
struct ReplayData {
    struct Slice {Color value;unsigned char pad[240]{};};
    Slice params[15]{};
    struct Packed {float x,y,z,u,v;};
    Packed packed[4]{};
    Color positions[4]{};
    std::array<float,2> uv[4]{};
    U narrow[4]{};
    std::array<std::uint16_t,4> wide[4]{};
    std::uint16_t ib16[6]{0,0,0,0,1,2};
    U ib32[6]{0,0,0,0,1,2};

    ReplayData() {
        params[1].value={.125f,1.f/32,.0625f,.0625f}; // Dynamic VS at 256.
        params[2].value={.125f,1.f/1024,.125f,0};
        params[3].value={.125f,1,.25f,0};
        params[4].value={.25f,.5f,.75f,0}; // Replacement PS at 1024, dynamic offset 0.
        params[5].value={0,0,0,2};params[6].value={0,0,0,4};
        params[11].value={16,0,0,0};params[12].value={32,0,0,0};
        params[13].value={1,0,0,0};params[14].value={1,2,0,0};
        const ttl::MaskParams opacity[2]={{1,0,0,2},{.5f,0,0,2}};
        for (U i=0;i<2;++i) std::memcpy(params[7+i].value.data(),&opacity[i],16);
        for (U i=1;i<4;++i) {
            const float u=i==2?2.f:0.f,v=i==3?2.f:0.f;
            packed[i]={u*2-1,v*2-1,.5f,u,v};
            positions[i]={0,u*2-1,v*2-1,.75f};
            uv[i]={u,v};
            narrow[i]=5;
            wide[i]={513,0,0,0};
        }
    }

    static Upload upload() {
        Upload data;
        for (auto &bg:data.background) bg.fill(backdrop);
        for (U i=0;i<pixels;++i) {
            data.rgba[0][i]={0,0,0,pack(i%4==0?.5f:1.f)};
            data.rgba[1][i]={0,0,0,pack(i%4==0 || i%4==3?.5f:1.f)};
            data.rgba[2][i]={pack(1.f),0,0,pack(i%4==2?.5f:0.f)};
            data.rgba[3][i]={0,0,0,pack(1.f)};
            data.rgba[4][i]={pack(float(1+i%4)/32),0,0,pack(1.f)};
            data.rgba[5][i]={0,0,pack(.5f),0};
            data.rgba[6][i]={0,0,0,pack(.25f)};
            data.rgba[7][i]={0,0,0,pack(.75f)};
            data.z.back()[i]=.25f;
        }
        return data;
    }

    static void verify(const Images::Result &result) {
        float glowError=0;
        for (U i=0;i<pixels;++i) {
            const U x=i%4;
            const auto albedo=float(1+x)/32;
            const Color a=x==0?backdrop:x==2?Color{1,0,0,1}:Color{.421875f+albedo,.3125f,.375f,1};
            const Color b=x==0 || x==3?backdrop:x==2?Color{2,0,0,1}:Color{.9072265625f+albedo,.4375f,1.125f,1};
            const auto &first=result[0][i],&second=result[1][i];
            for (U c=0;c<4;++c) {
                if (x==2 && c==1) {
                    // Native HSV reconstruction uses rounded thirds.
                    glowError=std::max({glowError,std::abs(first[c]),std::abs(second[c])});
                    CHECK(glowError<5e-7f);
                } else CHECK(first[c]==a[c] && second[c]==b[c]);
            }
            CHECK(result[2][i][3]==backdrop[3] && result[3][i][3]==backdrop[3]);
            for (U c=0;c<3;++c) {
                CHECK(result[2][i][c]==first[c]);
                CHECK(result[3][i][c]==(x==3?first[c]:(first[c]+second[c])*.5f));
            }
        }
        std::cout<<"referencePixels=16 replayPixels=16 maxReplayError=0 preservedAlpha=16 hsvResidual="<<glowError<<'\n';
    }
};
}
