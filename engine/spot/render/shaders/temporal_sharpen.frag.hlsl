// Contrast-adaptive sharpening (AMD FidelityFX CAS) of temporally resolved HDR: restores what resampling history
// softens, sharpening flat detail more than edges, which are left from ringing. At 0 it copies the image.
Texture2D<float4> image : register(t0, space2);
SamplerState imageSampler : register(s0, space2);
// The frame before resolving, whose alpha the image keeps; history holds depth there.
Texture2D<float4> scene : register(t1, space2);
SamplerState sceneSampler : register(s1, space2);

cbuffer Sharpen : register(b0, space3) {
    // The texel size, and the sharpness from 0 to 1.
    float4 settings;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// Sharpened in a compressed range, so very bright pixels do not drive the weights.
float3 Load(int2 pixel) {
    const int2 last = int2(round(1.0 / settings.xy)) - 1;
    const float3 color = max(image.Load(int3(clamp(pixel, int2(0, 0), last), 0)).rgb, 0.0);
    return color / (1.0 + max(color.r, max(color.g, color.b)));
}

float4 main(Input input) : SV_Target0 {
    const int2 pixel = int2(input.position.xy);
    const float3 center = Load(pixel);
    const float3 north = Load(pixel + int2(0, -1));
    const float3 south = Load(pixel + int2(0, 1));
    const float3 west = Load(pixel + int2(-1, 0));
    const float3 east = Load(pixel + int2(1, 0));
    const float3 low = min(center, min(min(north, south), min(west, east)));
    const float3 high = max(center, max(max(north, south), max(west, east)));
    const float3 amount = sqrt(saturate(min(low, 1.0 - high) / max(high, 1e-4)));
    const float3 weight = -amount * settings.z / lerp(8.0, 5.0, settings.z);
    // Within the neighbors' range, which keeps it from ringing and from the compressed range's end.
    const float3 sharpened = clamp((center + (north + south + west + east) * weight) / (1.0 + 4.0 * weight), low, high);
    return float4(sharpened / max(1.0 - max(sharpened.r, max(sharpened.g, sharpened.b)), 1e-4),
                  scene.Load(int3(pixel, 0)).a);
}
