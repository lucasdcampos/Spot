// Terrain lit as the engine's opaque surfaces are. surfaceTexture0 is the terrain's map: the ground's normal along X and
// Z in red and green, and how dry and how bare its first layer is in blue and alpha. Layers repeat from above:
// surfaceTexture1 and 2 are the first's color and normal map, 3 and 4 the second's, and lowColor the third's color, in
// the sixteenth slot, which the lit pass leaves free. Which layer covers where is worked out here, at every pixel, from
// the map's normal and the height.
#define SURFACE_LIGHTING_EXTRA_TEXTURE
#include "surface_lighting.hlsl"
#include "material_detail.hlsl"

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
    // The degrees from which the second layer covers and past which it covers wholly, the height under which the third
    // covers, and one over the meters it takes to cover wholly.
    float4 rules;
    // How sharply layers meet, and how much the ground's brightness drifts.
    float4 blend;
    // The first layer's dry color, and its bare ground's, at its texture's average brightness.
    float4 dryColor;
    float4 bareColor;
};

struct Input {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
};

static const float3 Luma = float3(0.3, 0.59, 0.11);
// Past every texture's last mip, which holds its average.
static const float AverageLevel = 16.0;
// The first layer again, this much larger and turned, as uneven ground without a pattern of its own.
static const float FarScale = 0.137;
static const float2x2 FarTurn = float2x2(0.8, -0.6, 0.6, 0.8);

float Smooth01(float from, float to, float value) {
    const float t = saturate((value - from) / max(to - from, 1e-4));
    return t * t * (3.0 - 2.0 * t);
}

float GetBrightness(float3 color, float average) {
    return dot(color, Luma) / max(average, 1e-3);
}

float4 main(Input input) : SV_Target0 {
    const float3 position = input.worldPosition;
    const float4 map = surfaceTexture0.Sample(surfaceSampler0, (position.xz - mapPlace.xy) * mapPlace.zw);
    const float2 across = map.xy * 2.0 - 1.0;
    const float3 surfaceNormal = normalize(float3(across.x, sqrt(saturate(1.0 - dot(across, across))), across.y));
    // As TerrainLook::GetCover() works it out: the second layer over the third, and both over the first.
    const float slope = degrees(acos(saturate(surfaceNormal.y)));
    const float steep = Smooth01(rules.x, rules.y, slope);
    const float low = saturate((rules.z - position.y) * rules.w) * (1.0 - steep);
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
    const float distance = length(position - cameraPosition.xyz);

    // Each layer only where it shows, with its brightness against its average, which says where its texels stand
    // higher; derivatives are taken before, so layers filter alike either way.
    float3 color0 = 0.0;
    float3 color1 = 0.0;
    float3 color2 = 0.0;
    float2 tilt0 = 0.0;
    float2 tilt1 = 0.0;
    float3 heights = 1.0;
    if (base > 0.004) {
        const float3 detail = surfaceTexture1.SampleGrad(surfaceSampler1, uv0, dx0, dy0).rgb;
        const float average = dot(surfaceTexture1.SampleLevel(surfaceSampler1, uv0, AverageLevel).rgb, Luma);
        const float3 far = surfaceTexture1
                               .SampleGrad(surfaceSampler1, mul(FarTurn, uv0) * FarScale, mul(FarTurn, dx0) * FarScale,
                                           mul(FarTurn, dy0) * FarScale)
                               .rgb;
        const float grain = GetBrightness(detail, average);
        const float clods = GetBrightness(far, average);
        // The larger copy's light and dark breaks up the repeats, more so farther away, where they line up in rows.
        float3 color = detail * tint0.rgb * lerp(1.0, clods, 0.3 + 0.35 * saturate((distance - 15.0) / 60.0));
        // Dry ground keeps the texture's grain in its own color.
        color = lerp(color, dryColor.rgb * (0.55 + 0.45 * grain), saturate(map.b * 1.3 - 0.2) * 0.75);
        // Bare ground shows in small uneven gaps among what grows on it, from the texture's darkest out, more of them
        // where there is more of it, and never covers the ground entirely.
        const float gaps = smoothstep(0.03, 0.34, map.a * 0.9 + (clods - 1.0) * 0.22 + (grain - 1.0) * 0.15);
        const float soil = saturate(map.a * 1.5) * gaps * 0.9;
        color = lerp(color, bareColor.rgb * (0.55 + 0.45 * grain) * (0.8 + 0.2 * clods), soil);
        color0 = color;
        heights.x = lerp(grain, 0.7, soil);
        tilt0 = (surfaceTexture2.SampleGrad(surfaceSampler2, uv0, dx0, dy0).xy * 2.0 - 1.0) * (1.0 - 0.5 * soil);
    }
    if (steep > 0.004) {
        const float3 detail = surfaceTexture3.SampleGrad(surfaceSampler3, uv1, dx1, dy1).rgb;
        heights.y = GetBrightness(detail, dot(surfaceTexture3.SampleLevel(surfaceSampler3, uv1, AverageLevel).rgb, Luma));
        color1 = detail * tint1.rgb;
        tilt1 = surfaceTexture4.SampleGrad(surfaceSampler4, uv1, dx1, dy1).xy * 2.0 - 1.0;
    }
    if (low > 0.004) {
        const float3 detail = lowColor.SampleGrad(lowSampler, uv2, dx2, dy2).rgb;
        heights.z = GetBrightness(detail, dot(lowColor.SampleLevel(lowSampler, uv2, AverageLevel).rgb, Luma));
        color2 = detail * tint2.rgb;
    }

    // Where layers meet, the higher texels of each push it over the others, then the shares sharpen toward the
    // largest, so edges run along the textures' detail; a layer with no share keeps none.
    float3 weights = float3(base, steep, low);
    if (blend.x > 0.0) {
        weights *= exp2((heights - 1.0) * (blend.x * 4.0));
        weights /= max(dot(weights, 1.0), 1e-5);
        weights = pow(weights, 1.0 + blend.x * 2.0);
        weights /= max(dot(weights, 1.0), 1e-5);
    }
    float3 color = color0 * weights.x + color1 * weights.y + color2 * weights.z;
    const float2 tilt = tilt0 * (layer0.y * weights.x) + tilt1 * (layer1.y * weights.y);
    const float roughness = layer0.z * weights.x + layer1.z * weights.y + layer2.z * weights.z;
    if (blend.y > 0.0) {
        color *= GetMaterialMacroVariation(position, 1.0 / max(layer0.x, 1e-3), blend.y);
    }

    const float3 tangent = normalize(float3(1.0, 0.0, 0.0) - surfaceNormal * surfaceNormal.x);
    const float3 bitangent = cross(surfaceNormal, tangent);
    const float3 normal =
        normalize(tangent * tilt.x + bitangent * tilt.y + surfaceNormal * sqrt(saturate(1.0 - dot(tilt, tilt))));
    return float4(ShadeOpaqueSurface(position, normal, surfaceNormal, input.position.xy, saturate(color), 0.0,
                                     roughness, 1.0, float3(0.0, 0.0, 0.0), false, GetSpecularNormalVariance(normal),
                                     0.0),
                  1.0);
}
