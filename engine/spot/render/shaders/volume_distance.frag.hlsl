// The distances an irradiance volume probe sees across one face of its capture: their mean and the mean of their
// squares, in red and green, which surfaces compare their distance to the probe with (Chebyshev's inequality, as DDGI
// does) to leave out probes behind walls. Alpha is 1 for a captured probe; clearing writes 0, which surfaces skip.
Texture2D<float> depth : register(t0, space2);
SamplerState depthSampler : register(s0, space2);

cbuffer Distance : register(b0, space3) {
    // Takes the face's clip space to its view space.
    float4x4 inverseProjection;
    // The face's size in pixels, the longest distance that counts, and 1 to clear instead.
    float4 params;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

#define SAMPLES 8

float4 main(Input input) : SV_Target0 {
    if (params.w > 0.5) {
        return 0.0;
    }
    const float size = params.x;
    const float longest = params.y;
    float sum = 0.0;
    float squares = 0.0;
    for (uint y = 0; y < SAMPLES; ++y) {
        for (uint x = 0; x < SAMPLES; ++x) {
            const float2 uv = (float2(x, y) + 0.5) / SAMPLES;
            const float stored = depth.Load(int3(uv * size, 0));
            float distance = longest;
            if (stored < 1.0) {
                const float4 view = mul(inverseProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, stored, 1.0));
                distance = min(length(view.xyz / view.w), longest);
            }
            sum += distance;
            squares += distance * distance;
        }
    }
    const float count = SAMPLES * SAMPLES;
    return float4(sum / count, squares / count, 0.0, 1.0);
}
