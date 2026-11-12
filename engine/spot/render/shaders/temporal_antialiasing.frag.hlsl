// Temporal antialiasing: blends the jittered frame with the history reprojected through the camera's depth. History
// is clipped to the variance of the current colors around the pixel (Salvi 2016) and dropped where the previous depth
// at the reprojected point disagrees, which is where something moved on its own or came into view.
Texture2D<float4> current : register(t0, space2);
SamplerState currentSampler : register(s0, space2);
Texture2D<float> depth : register(t1, space2);
SamplerState depthSampler : register(s1, space2);
// Resolved color, and the view depth of each pixel in alpha.
Texture2D<float4> history : register(t2, space2);
SamplerState historySampler : register(s2, space2);

cbuffer Resolve : register(b0, space3) {
    // From the current clip space, relative to the camera's position, to the previous unjittered clip space.
    float4x4 reprojection;
    // From the current clip space to the previous camera's view space.
    float4x4 toPreviousView;
    float4x4 inverseProjection;
    float4 viewSize;
    // The jitter in texture coordinates, the history weight, and 1 when there is history.
    float4 params;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// View depths beyond this are the sky's, and stay within half precision.
static const float FarDepth = 60000.0;

float4 GetClip(int2 pixel, float stored) {
    const float2 uv = (float2(pixel) + 0.5) * viewSize.zw;
    return float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, stored, 1.0);
}

float GetViewDepth(int2 pixel, float stored) {
    const float4 view = mul(inverseProjection, GetClip(pixel, stored));
    return min(-view.z / view.w, FarDepth);
}

// Compresses HDR so a few very bright samples cannot dominate the blend or flicker (Karis 2014); invertible.
float3 Compress(float3 color) {
    return color / (1.0 + max(color.r, max(color.g, color.b)));
}

float3 Expand(float3 color) {
    return color / max(1.0 - max(color.r, max(color.g, color.b)), 1e-4);
}

float3 ToYCoCg(float3 c) {
    return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0.0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25)));
}

float3 FromYCoCg(float3 c) {
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float3 LoadCurrent(int2 pixel) {
    const float3 color = current.Load(int3(pixel, 0)).rgb;
    // NaNs from any earlier pass would otherwise live on in history.
    return any(isnan(color)) ? float3(0.0, 0.0, 0.0) : Compress(max(color, 0.0));
}

float3 SampleHistory(float2 uv) {
    return history.SampleLevel(historySampler, uv, 0.0).rgb;
}

// Catmull-Rom in five bilinear taps (Jimenez 2016), which keeps history sharp as it is resampled every frame.
float3 SampleHistoryCatmullRom(float2 uv) {
    const float2 at = uv * viewSize.xy;
    const float2 center = floor(at - 0.5) + 0.5;
    const float2 f = at - center;
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const float2 w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2;
    const float2 t0 = (center - 1.0) * viewSize.zw;
    const float2 t3 = (center + 2.0) * viewSize.zw;
    const float2 t12 = (center + w2 / w12) * viewSize.zw;
    float3 sum = SampleHistory(float2(t12.x, t0.y)) * (w12.x * w0.y);
    sum += SampleHistory(float2(t0.x, t12.y)) * (w0.x * w12.y);
    sum += SampleHistory(t12) * (w12.x * w12.y);
    sum += SampleHistory(float2(t3.x, t12.y)) * (w3.x * w12.y);
    sum += SampleHistory(float2(t12.x, t3.y)) * (w12.x * w3.y);
    const float weight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / weight, 0.0);
}

// Moves the history toward the box's center until it is inside, rather than clamping each channel, which would shift
// its hue (Playdead, Pedersen 2016).
float3 ClipToBox(float3 color, float3 low, float3 high) {
    const float3 middle = 0.5 * (high + low);
    const float3 extents = 0.5 * (high - low) + 1e-5;
    const float3 offset = color - middle;
    const float3 scale = abs(extents / offset);
    return middle + offset * saturate(min(scale.x, min(scale.y, scale.z)));
}

float4 main(Input input) : SV_Target0 {
    const int2 pixel = int2(input.position.xy);
    const int2 last = int2(viewSize.xy) - 1;
    float stored[9];
    float3 sum = 0.0;
    float3 sumSquares = 0.0;
    float3 center = 0.0;
    int2 closest = pixel;
    float closestStored = 2.0;
    [unroll] for (int i = 0; i < 9; ++i) {
        const int2 at = clamp(pixel + int2(i % 3 - 1, i / 3 - 1), int2(0, 0), last);
        const float3 color = LoadCurrent(at);
        const float3 converted = ToYCoCg(color);
        sum += converted;
        sumSquares += converted * converted;
        stored[i] = depth.Load(int3(at, 0));
        if (stored[i] < closestStored) {
            closestStored = stored[i];
            closest = at;
        }
        if (i == 4) {
            center = color;
        }
    }
    const float viewDepth = GetViewDepth(pixel, stored[4]);
    if (params.w < 0.5) {
        return float4(Expand(center), viewDepth);
    }

    // Motion from the nearest surface around the pixel, so edges of what is in front move with it.
    const float4 previousClip = mul(reprojection, GetClip(closest, closestStored));
    const float2 previousUv = float2(previousClip.x, -previousClip.y) / previousClip.w * 0.5 + 0.5;
    const float2 closestUv = (float2(closest) + 0.5) * viewSize.zw;
    const float2 motion = closestUv - params.xy - previousUv;
    const float2 historyUv = input.uv - motion;
    float confidence = previousClip.w > 0.0 && all(historyUv > 0.0) && all(historyUv < 1.0) ? 1.0 : 0.0;

    if (confidence > 0.0 && stored[4] < 1.0) {
        const float4 previousView = mul(toPreviousView, GetClip(pixel, stored[4]));
        const float expected = -previousView.z / previousView.w;
        // History is resampled a fraction of a pixel away, so slopes need the depth they cover across a pixel.
        const float left = GetViewDepth(pixel, stored[3]);
        const float right = GetViewDepth(pixel, stored[5]);
        const float up = GetViewDepth(pixel, stored[1]);
        const float down = GetViewDepth(pixel, stored[7]);
        const float slope = max(min(abs(viewDepth - left), abs(viewDepth - right)),
                                min(abs(viewDepth - up), abs(viewDepth - down)));
        const float tolerance = 0.01 * expected + 2.0 * slope + 1e-3;
        const float2 texel = historyUv * viewSize.xy - 0.5;
        const int2 base = int2(floor(texel));
        float difference = FarDepth;
        [unroll] for (int j = 0; j < 4; ++j) {
            const int2 at = clamp(base + int2(j % 2, j / 2), int2(0, 0), last);
            difference = min(difference, abs(history.Load(int3(at, 0)).a - expected));
        }
        confidence = saturate(2.0 - difference / tolerance);
    }

    const float3 mean = sum / 9.0;
    const float3 deviation = sqrt(max(sumSquares / 9.0 - mean * mean, 0.0));
    const float3 previous = Compress(SampleHistoryCatmullRom(historyUv));
    const float3 clipped = FromYCoCg(ClipToBox(ToYCoCg(previous), mean - deviation, mean + deviation));

    // Fast motion takes more of the current frame, which history would otherwise smear.
    const float speed = length(motion * viewSize.xy);
    const float currentWeight = lerp(1.0, lerp(1.0 - params.z, 0.35, saturate(speed / 32.0)), confidence);
    return float4(Expand(lerp(clipped, center, currentWeight)), viewDepth);
}
