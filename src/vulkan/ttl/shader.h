#pragma once
#include <string_view>

namespace ef::ttl {
inline constexpr std::string_view compositeSource=R"hlsl(
// EF-Vulkan-Libs fullscreen composition. Bind the linear scene as attachment 0.
// Source RGB has coverage applied. Source A multiplies destination RGB.
#ifdef VERTEX_SHADER
float4 main(uint vertex : SV_VertexID) : SV_Position {
    float2 corner = float2((vertex << 1) & 2, vertex & 2);
    return float4(corner * 2.0 - 1.0, 0.0, 1.0);
}
#endif

#ifdef PIXEL_SHADER
// Each pair holds front then back. All descriptor indices below are constant.
Texture2D<float4> litOpacity[8] : register(t0);
Texture2D<float> faceDepth[8] : register(t8);
Texture2D<float> opaqueDepth : register(t16);
struct Settings { uint pairs; int originX; int originY; };
[[vk::push_constant]] ConstantBuffer<Settings> config;

struct Face {
    float z;
    float4 rgba;
};

Face visibleFace(float z, float4 rgba, float scene) {
    Face face;
    bool keep = z > 0.0 && z >= scene && rgba.a > 0.0;
    face.z = keep ? z : 0.0;
    face.rgba = keep ? rgba : 0.0;
    return face;
}

// An adjacent compare-exchange keeps equal-depth faces in input order.
void order(inout Face left, inout Face right) {
    bool swap = left.z > right.z;
    Face a = left;
    left.z = swap ? right.z : a.z;
    left.rgba = swap ? right.rgba : a.rgba;
    right.z = swap ? a.z : right.z;
    right.rgba = swap ? a.rgba : right.rgba;
}

void over(inout float4 outColor, Face face) {
    float a = saturate(face.rgba.a);
    outColor.rgb = face.rgba.rgb * a + outColor.rgb * (1.0 - a);
    outColor.a *= 1.0 - a;
}

float4 main(float4 position : SV_Position) : SV_Target0 {
    uint pairs = config.pairs;
    if (pairs < 1 || pairs > 4) discard;
    int3 screen = int3(int2(position.xy), 0);
    int3 p = screen - int3(config.originX, config.originY, 0);
    float scene = opaqueDepth.Load(screen);
    // Only completed earlier pairs were archived. The final pair is still
    // in the live attachment, with its original screen-space coordinates.
    #define AT(I) ((I) < 2u * (pairs-1u) ? p : screen)
    #define FETCH(I) visibleFace(faceDepth[I].Load(AT(I)), litOpacity[I].Load(AT(I)), scene)
    // Insert a new face into a sorted prefix, using constant local indices too.
    // Keep the ordering stable without key packing or a depth epsilon.
    #define INSERT_1 order(f[0], f[1])
    #define INSERT_2 order(f[1], f[2]); INSERT_1
    #define INSERT_3 order(f[2], f[3]); INSERT_2
    #define INSERT_4 order(f[3], f[4]); INSERT_3
    #define INSERT_5 order(f[4], f[5]); INSERT_4
    #define INSERT_6 order(f[5], f[6]); INSERT_5
    #define INSERT_7 order(f[6], f[7]); INSERT_6
    Face f[8];
    f[0] = FETCH(0);
    f[1] = FETCH(1);
    INSERT_1;
    if (pairs >= 2) {
        f[2] = FETCH(2);
        f[3] = FETCH(3);
        INSERT_2;
        INSERT_3;
    }
    if (pairs >= 3) {
        f[4] = FETCH(4);
        f[5] = FETCH(5);
        INSERT_4;
        INSERT_5;
    }
    if (pairs >= 4) {
        f[6] = FETCH(6);
        f[7] = FETCH(7);
        INSERT_6;
        INSERT_7;
    }
    #undef FETCH
    #undef AT
    #undef INSERT_1
    #undef INSERT_2
    #undef INSERT_3
    #undef INSERT_4
    #undef INSERT_5
    #undef INSERT_6
    #undef INSERT_7
    float4 result = float4(0.0, 0.0, 0.0, 1.0);
    over(result, f[0]); over(result, f[1]);
    if (pairs >= 2) { over(result, f[2]); over(result, f[3]); }
    if (pairs >= 3) { over(result, f[4]); over(result, f[5]); }
    if (pairs >= 4) { over(result, f[6]); over(result, f[7]); }
    if (result.a >= 1.0) discard;
    return result;
}
#endif
)hlsl";
}
