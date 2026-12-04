Texture2D<float4> previous : register(t0, space0);
SamplerState previousSampler : register(s0, space0);
StructuredBuffer<uint> histogram : register(t1, space0);
RWTexture2D<float4> result : register(u0, space1);

cbuffer Adaptation : register(b0, space2) {
    // Exposure limits and retained histogram percentiles.
    float4 limits;
    // Light and dark adaptation rates, frame duration, and whether history is reset.
    float4 timing;
};

groupshared uint prefix[256];
groupshared float2 moments[256];

[numthreads(256, 1, 1)]
void main(uint index : SV_GroupIndex) {
    prefix[index] = histogram[index];
    GroupMemoryBarrierWithGroupSync();
    for (uint offset = 1; offset < 256; offset *= 2) {
        const uint add = index >= offset ? prefix[index - offset] : 0;
        GroupMemoryBarrierWithGroupSync();
        prefix[index] += add;
        GroupMemoryBarrierWithGroupSync();
    }
    const float total = float(prefix[255]);
    const float before = index > 0 ? float(prefix[index - 1]) : 0.0;
    const float retained = max(0.0, min(float(prefix[index]), total * limits.w) - max(before, total * limits.z));
    const float logLuminance = -12.0 + (float(index) - 0.5) * (24.0 / 255.0);
    moments[index] = float2(retained * logLuminance, retained);
    GroupMemoryBarrierWithGroupSync();
    for (uint stride = 128; stride > 0; stride /= 2) {
        if (index < stride) {
            moments[index] += moments[index + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (index == 0) {
        const float4 old = previous.SampleLevel(previousSampler, float2(0.5, 0.5), 0.0);
        const float oldExposure = max(old.r, 1e-6);
        const bool reset = timing.w > 0.5 || old.a < 0.5;
        const float luminance = moments[0].y > 0.0 ? exp2(moments[0].x / moments[0].y) : 0.0;
        const float target = luminance > 0.0 ? clamp(0.18 / luminance, limits.x, limits.y)
                                             : clamp(oldExposure, limits.x, limits.y);
        const float rate = target < oldExposure ? timing.x : timing.y;
        const float blend = reset ? 1.0 : 1.0 - exp(-rate * timing.z);
        const float exposure = clamp(exp2(lerp(log2(oldExposure), log2(target), blend)), limits.x, limits.y);
        result[uint2(0, 0)] = float4(exposure, luminance, target, luminance > 0.0 ? 1.0 : (reset ? 0.0 : old.a));
    }
}
