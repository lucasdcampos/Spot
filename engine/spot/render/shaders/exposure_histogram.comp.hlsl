Texture2D<float4> image : register(t0, space0);
SamplerState imageSampler : register(s0, space0);
RWStructuredBuffer<uint> histogram : register(u0, space1);

cbuffer Metering : register(b0, space2) {
    // Source size and sampled grid size.
    uint4 sizes;
    // Sampling stride, center weight, unused, unused.
    float4 settings;
};

groupshared uint bins[256];

[numthreads(16, 16, 1)]
void main(uint3 pixel : SV_DispatchThreadID, uint index : SV_GroupIndex) {
    bins[index] = 0;
    GroupMemoryBarrierWithGroupSync();
    if (all(pixel.xy < sizes.zw)) {
        const float2 uv = (min((float2(pixel.xy) + 0.5) * settings.x, float2(sizes.xy) - 0.5)) / float2(sizes.xy);
        const float3 color = image.SampleLevel(imageSampler, uv, 0.0).rgb;
        const float luminance = dot(max(color, 0.0), float3(0.2126, 0.7152, 0.0722));
        // Bin zero is reserved for black; excluding it avoids metering letterboxes and empty backgrounds.
        if (isfinite(luminance) && luminance > 1e-6) {
            const float level = saturate((log2(luminance) + 12.0) / 24.0);
            const uint bin = 1 + min((uint)(level * 255.0), 254u);
            const float2 centered = uv * 2.0 - 1.0;
            const uint weight = 1 + (uint)round(3.0 * settings.y * saturate(1.0 - dot(centered, centered)));
            InterlockedAdd(bins[bin], weight);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (bins[index] > 0) {
        InterlockedAdd(histogram[index], bins[index]);
    }
}
