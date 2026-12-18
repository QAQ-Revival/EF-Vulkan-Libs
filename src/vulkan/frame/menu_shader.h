#pragma once
namespace ef {
inline constexpr char menuShader[]=R"(
Texture1D<float4> IniParams : register(t120);
Texture2D<float4> Widget : register(t100);
SamplerState LinearSampler : register(s0);
struct Vertex {float4 position : SV_Position;float2 uv : TEXCOORD0;};
#ifdef VERTEX_SHADER
Vertex main(uint vertex:SV_VertexID) {
    Vertex v;
    float2 corner=float2(vertex&1,vertex>>1);
    float4 region=IniParams[2];
    v.uv=all(region.zw>0)?region.xy+corner*region.zw:corner;
    float4 rect=IniParams[0];
    float2 p=rect.xy+corner*rect.zw;
    v.position=float4(2*p.x-1,1-2*p.y,0,1);
    return v;
}
#else
// Built-in artwork for unskinned colour controls. Coordinates have the
// same orientation as the menu cursor, with hue zero at the right.
float4 paletteIcon(float2 uv,int icon) {
    float2 p=uv*2-1;
    float r=length(p);
    float aa=max(length(fwidth(p)),0.002);
    float3 ink=float3(0.95,0.97,1);
    float3 accent=float3(1,0.47,0.30);
    if (icon==2 || icon==3) {
        float hue=r>0.0001?atan2(p.y,p.x)/6.28318530718:0;
        float3 wheel=saturate(abs(frac(hue+float3(0,0.6666667,0.3333333))*6-3)-1);
        return float4(lerp(icon==2?float3(1,1,1):float3(0,0,0),wheel,saturate(r)),
                      1-smoothstep(1-aa,1,r));
    }
    if (icon==4) {
        float ring=abs(r-.62);
        return float4(ink*(1-smoothstep(.10,.10+aa,ring)),1-smoothstep(.23,.23+aa,ring));
    }
    if (icon==9) return float4(lerp(float3(.19,.22,.27),accent,uv.x),1);
    if (icon==10) return float4(ink,1-smoothstep(.65,.8,abs(p.x)));
    float2 q=abs(p)-.8;
    float edge=length(max(q,0))+min(max(q.x,q.y),0)-.18;
    if (icon==12) return float4(accent,1-smoothstep(.055,.055+aa,abs(edge+.06)));
    float3 base=icon==1?float3(.067,.079,.11):float3(.17,.20,.26);
    float glyph=0;
    if (icon==5) {
        glyph=(1-smoothstep(.07,.07+aa,abs(r-.47)))*(p.y>0 || p.x<.22);
        glyph=max(glyph,1-smoothstep(.125,.125+aa,abs(p.x-.14)+abs(p.y+.46)));
    } else if (icon==6) {
        glyph=1-smoothstep(.5,.5+aa,r);
        if (p.x<0) glyph*=smoothstep(.36,.36+aa,r);
    } else if (icon==7) {
        float d=min(r,length(abs(p)-.375));
        glyph=1-smoothstep(.095,.095+aa,d);
    } else if (icon==8) {
        glyph=(1-smoothstep(.075,.075+aa,abs(abs(p.x)-abs(p.y))))*(1-smoothstep(.55,.55+aa,r));
    } else if (icon>=13) {
        int count=icon-12;
        for (int i=0;i<4;i++) if (i<count) {
            float d=length(p-float2((i-.5*(count-1))*.31,0));
            glyph=max(glyph,1-smoothstep(.075,.075+aa,d));
        }
    }
    return float4(lerp(base,ink,glyph),.96*(1-smoothstep(-aa,0,edge)));
}
float4 main(Vertex v):SV_Target0 {
    float4 options=IniParams[1];
    if (options.x==0 && IniParams[3].x>0) return paletteIcon(v.uv,int(IniParams[3].x));
    float4 color=options.x>0 ? Widget.SampleLevel(LinearSampler,v.uv,0) : float4(0.10,0.11,0.14,0.94);
    if (options.y>0) color.rgb=lerp(color.rgb,float3(1,1,1),0.13);
    if (options.z<=0) color.a*=0.5;
    if (options.w>=0) {
        float progress=saturate(options.w);
        float marker=max(fwidth(v.uv.x)*2.0,0.004);
        if (abs(v.uv.x-progress)<marker) color=float4(1,1,1,1);
        else if (v.uv.x<progress && v.uv.y>=0.72) color=float4(1,0.29,0.49,1);
    }
    return color;
}
#endif
)";
}
