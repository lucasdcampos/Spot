// Bring half-resolution AO/contact visibility to every pixel: bilinear between the four nearest texels, each weighed by
// how near its own depth is to the pixel's, so it does not bleed across silhouettes.
Texture2D<float4> occlusion : register(t0, space2);
SamplerState occlusionSampler : register(s0, space2);
Texture2D<float> depth : register(t1, space2);
SamplerState depthSampler : register(s1, space2);

cbuffer Upsample : register(b0, space3) {
    float4x4 inverseProjection;
    // The occlusion's size in zw.
    float4 stepAndSize;
    // World radius, pixels of depth per occlusion texel, and the depth's size.
    float4 params;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float GetViewDepth(int2 pixel, float stored) {
    const float2 uv = (float2(pixel) + 0.5) / params.zw;
    const float4 view = mul(inverseProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, stored, 1.0));
    return view.z / view.w;
}

float4 main(Input input) : SV_Target0 {
    const int2 pixel = int2(input.position.xy);
    const float stored = depth.Load(int3(pixel, 0));
    if (stored >= 1.0) {
        return float4(1.0, 0.5, 0.5, 1.0);
    }
    const float scale = params.y;
    const float z = GetViewDepth(pixel, stored);
    // Each texel of the occlusion was worked out at the pixel scale times its own.
    const float2 at = (float2(pixel) + 0.5) / scale - 0.5;
    const int2 base = int2(floor(at));
    const float2 f = at - float2(base);
    const int2 last = int2(stepAndSize.zw) - 1;
    const float tolerance = max(params.x * 0.1, abs(z) * 0.002);
    float4 sum = 0.0;
    float weight = 0.0;
    float4 nearest = 0.0;
    float nearestDistance = 1e30;
    [unroll] for (int i = 0; i < 4; ++i) {
        const int2 offset = int2(i & 1, i >> 1);
        const int2 texel = clamp(base + offset, int2(0, 0), last);
        const int2 source = min(texel * (int)scale, int2(params.zw) - 1);
        const float tapStored = depth.Load(int3(source, 0));
        const float4 tap = occlusion.Load(int3(texel, 0));
        const float distance = tapStored >= 1.0 ? 1e30 : abs(GetViewDepth(source, tapStored) - z);
        const float2 bilinear = lerp(1.0 - f, f, float2(offset));
        const float tapWeight = bilinear.x * bilinear.y * exp2(-distance / tolerance * 4.0);
        sum += tap * tapWeight;
        weight += tapWeight;
        if (distance < nearestDistance) {
            nearestDistance = distance;
            nearest = tap;
        }
    }
    // Where no texel is near the pixel's depth, as on thin things the half resolution missed, the nearest one stands.
    return weight > 1e-4 ? sum / weight : nearest;
}
