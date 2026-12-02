// Terrain lit as the engine's opaque surfaces are. surfaceTexture0 is the terrain's map: the ground's normal along X and
// Z in red and green, and how much its second and third layers cover in blue and alpha. Layers repeat from above:
// surfaceTexture1 and 2 are the first's color and normal map, 3 and 4 the second's, and lowColor the third's color, in
// the sixteenth slot, which the lit pass leaves free.
#define SURFACE_LIGHTING_EXTRA_TEXTURE
#include "surface_lighting.hlsl"

Texture2D<float4> lowColor : register(t15, space2);
SamplerState lowSampler : register(s15, space2);

cbuffer TerrainLook : register(b1, space3) {
    // The first sample's X and Z, and one over the terrain's size along each.
    float4 mapPlace;
    // Per layer: one over its tile size, its normal scale (0 without a normal map) and roughness.
    float4 layer0;
    float4 layer1;
    float4 layer2;
    float4 tint0;
    float4 tint1;
    float4 tint2;
};

struct Input {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
};

float4 main(Input input) : SV_Target0 {
    const float3 position = input.worldPosition;
    const float4 map = surfaceTexture0.Sample(surfaceSampler0, (position.xz - mapPlace.xy) * mapPlace.zw);
    const float2 across = map.xy * 2.0 - 1.0;
    const float3 surfaceNormal = normalize(float3(across.x, sqrt(saturate(1.0 - dot(across, across))), across.y));
    // The second layer over the third, and both over the first.
    const float steep = map.b;
    const float low = map.a * (1.0 - steep);
    const float base = 1.0 - steep - low;

    const float2 uv0 = position.xz * layer0.x;
    const float2 uv1 = position.xz * layer1.x;
    const float2 uv2 = position.xz * layer2.x;
    const float2 dx0 = ddx(uv0);
    const float2 dy0 = ddy(uv0);
    const float2 dx1 = ddx(uv1);
    const float2 dy1 = ddy(uv1);
    const float2 dx2 = ddx(uv2);
    const float2 dy2 = ddy(uv2);
    // Each layer only where it shows; derivatives are taken before, so layers filter alike either way.
    float3 color = 0.0;
    float2 tilt = 0.0;
    float roughness = 0.0;
    if (base > 0.004) {
        color += surfaceTexture1.SampleGrad(surfaceSampler1, uv0, dx0, dy0).rgb * tint0.rgb * base;
        tilt += (surfaceTexture2.SampleGrad(surfaceSampler2, uv0, dx0, dy0).xy * 2.0 - 1.0) * (layer0.y * base);
        roughness += layer0.z * base;
    }
    if (steep > 0.004) {
        color += surfaceTexture3.SampleGrad(surfaceSampler3, uv1, dx1, dy1).rgb * tint1.rgb * steep;
        tilt += (surfaceTexture4.SampleGrad(surfaceSampler4, uv1, dx1, dy1).xy * 2.0 - 1.0) * (layer1.y * steep);
        roughness += layer1.z * steep;
    }
    if (low > 0.004) {
        color += lowColor.SampleGrad(lowSampler, uv2, dx2, dy2).rgb * tint2.rgb * low;
        roughness += layer2.z * low;
    }

    const float3 tangent = normalize(float3(1.0, 0.0, 0.0) - surfaceNormal * surfaceNormal.x);
    const float3 bitangent = cross(surfaceNormal, tangent);
    const float3 normal =
        normalize(tangent * tilt.x + bitangent * tilt.y + surfaceNormal * sqrt(saturate(1.0 - dot(tilt, tilt))));
    return float4(ShadeOpaqueSurface(position, normal, surfaceNormal, input.position.xy, color, 0.0, roughness, 1.0,
                                     float3(0.0, 0.0, 0.0), false, GetSpecularNormalVariance(normal), 0.0),
                  1.0);
}
