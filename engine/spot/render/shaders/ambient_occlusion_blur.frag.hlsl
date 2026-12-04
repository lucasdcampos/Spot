// Reconstruct AO/contact visibility along each axis without crossing geometric normals or receiving planes.
Texture2D<float4> occlusion : register(t0, space2);
SamplerState occlusionSampler : register(s0, space2);
Texture2D<float> depth : register(t1, space2);
SamplerState depthSampler : register(s1, space2);

cbuffer Blur : register(b0, space3) {
    float4x4 inverseProjection;
    // The step along an axis, and the occlusion's size.
    float4 stepAndSize;
    // World radius, pixels of depth per occlusion texel, and the depth's size.
    float4 params;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

static const float Weights[5] = {0.153170, 0.144893, 0.122649, 0.092902, 0.062970};

float3 GetViewPosition(int2 pixel, float stored) {
    const float2 uv = (float2(pixel) + 0.5) / params.zw;
    const float4 view = mul(inverseProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, stored, 1.0));
    return view.xyz / view.w;
}

float3 DecodeNormal(float2 encoded) {
    const float2 f = encoded * 2.0 - 1.0;
    float3 n = float3(f, 1.0 - abs(f.x) - abs(f.y));
    const float fold = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -fold : fold, n.y >= 0.0 ? -fold : fold);
    return normalize(n);
}

float4 main(Input input) : SV_Target0 {
    const int2 pixel = int2(input.position.xy);
    const int scale = (int)params.y;
    const int2 depthLast = int2(params.zw) - 1;
    const int2 source = min(pixel * scale, depthLast);
    const float stored = depth.Load(int3(source, 0));
    const float4 center = occlusion.Load(int3(pixel, 0));
    if (stored >= 1.0) {
        return float4(1.0, 0.5, 0.5, 1.0);
    }
    const float3 position = GetViewPosition(source, stored);
    const float3 normal = DecodeNormal(center.gb);
    const int2 last = int2(stepAndSize.zw) - 1;
    float2 sum = center.ra * Weights[0];
    float weight = Weights[0];
    const float tolerance = max(params.x * 0.1, abs(position.z) * 0.001);
    [unroll] for (int i = 1; i < 5; ++i) {
        [unroll] for (int side = -1; side <= 1; side += 2) {
            const int2 at = clamp(pixel + int2(stepAndSize.xy) * (i * side), int2(0, 0), last);
            const int2 tapSource = min(at * scale, depthLast);
            const float tapDepth = depth.Load(int3(tapSource, 0));
            if (tapDepth >= 1.0) {
                continue;
            }
            const float4 tap = occlusion.Load(int3(at, 0));
            const float3 tapNormal = DecodeNormal(tap.gb);
            const float3 delta = GetViewPosition(tapSource, tapDepth) - position;
            const float planeDistance = max(abs(dot(normal, delta)), abs(dot(tapNormal, delta)));
            const float normalWeight = pow(saturate(dot(normal, tapNormal)), 8.0);
            const float tapWeight = Weights[i] * normalWeight * exp2(-planeDistance / tolerance * 4.0);
            sum += tap.ra * tapWeight;
            weight += tapWeight;
        }
    }
    const float2 blurred = sum / weight;
    return float4(blurred.x, center.gb, blurred.y);
}
