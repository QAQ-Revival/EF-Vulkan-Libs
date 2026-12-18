#pragma once
namespace ef {
// Half-stop histograms of one colour image, from 2^-12 to 2^12. Each
// invocation folds a 16 by 16 tile locally, so the shared counters see a
// few updates per tile instead of two per texel.
inline constexpr char luminanceShader[]=R"(
Texture2D<float4> Source : register(t0);
RWStructuredBuffer<uint> Result : register(u0);
#define BUCKETS 48
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width,height;
    Source.GetDimensions(width,height);
    uint2 first=id.xy*16;
    if (first.x>=width || first.y>=height) return;
    uint2 last=min(first+16,uint2(width,height));
    uint luma[BUCKETS],channel[BUCKETS];
    uint i;
    for (i=0;i<BUCKETS;++i) {luma[i]=0;channel[i]=0;}
    uint lumaBelow=0,lumaAbove=0,channelBelow=0,channelAbove=0,negative=0,invalid=0,top=0,texels=0;
    uint alphaZero=0,alphaOne=0;
    for (uint row=first.y;row<last.y;++row) for (uint column=first.x;column<last.x;++column) {
        float4 texel=Source.Load(int3(column,row,0));
        float3 c=texel.rgb;
        ++texels;
        if (texel.a<=0) ++alphaZero;
        else if (texel.a>=1) ++alphaOne;
        if (any(isnan(c)) || any(isinf(c))) {++invalid;continue;}
        if (any(c<0)) ++negative;
        float3 p=max(c,0);
        float peak=max(p.r,max(p.g,p.b));
        float weighted=dot(p,float3(0.2126,0.7152,0.0722));
        top=max(top,asuint(peak));
        float stop=weighted>0?floor(log2(weighted)*2+24):-1;
        if (stop<0) ++lumaBelow;
        else if (stop>=BUCKETS) ++lumaAbove;
        else ++luma[uint(stop)];
        stop=peak>0?floor(log2(peak)*2+24):-1;
        if (stop<0) ++channelBelow;
        else if (stop>=BUCKETS) ++channelAbove;
        else ++channel[uint(stop)];
    }
    for (i=0;i<BUCKETS;++i) {
        if (luma[i]) InterlockedAdd(Result[i],luma[i]);
        if (channel[i]) InterlockedAdd(Result[BUCKETS+i],channel[i]);
    }
    if (lumaBelow) InterlockedAdd(Result[96],lumaBelow);
    if (lumaAbove) InterlockedAdd(Result[97],lumaAbove);
    if (channelBelow) InterlockedAdd(Result[98],channelBelow);
    if (channelAbove) InterlockedAdd(Result[99],channelAbove);
    if (negative) InterlockedAdd(Result[100],negative);
    if (invalid) InterlockedAdd(Result[101],invalid);
    InterlockedMax(Result[102],top);
    InterlockedAdd(Result[103],texels);
    if (alphaZero) InterlockedAdd(Result[104],alphaZero);
    if (alphaOne) InterlockedAdd(Result[105],alphaOne);
}
)";
}
