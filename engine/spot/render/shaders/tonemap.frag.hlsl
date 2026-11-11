cbuffer Tonemap : register(b0, space3) {
    // The exposure, the operator (0 ACES, 1 AgX, 2 linear), whether to dither, and how much of the bloom to add.
    float4 settings;
    // The white balance's scale of each channel, and the contrast.
    float4 balanceAndContrast;
    // The saturation, how dark the vignette makes the corners, where it starts from the middle (0) to the corners
    // (1), and how much of the LUT applies.
    float4 grading;
    // The LUT's size: the side of its cube; and 1 in y when the bloom takes its share of the image in place of being
    // added to it.
    float4 lutSizeAndBloom;
};

Texture2D<float4> hdr : register(t0, space2);
SamplerState hdrSampler : register(s0, space2);
// The glow of the image's brightest light, at half its size; black without bloom.
Texture2D<float4> bloom : register(t1, space2);
SamplerState bloomSampler : register(s1, space2);
// A color cube laid out as a strip of its blue slices, side by side, mapping sRGB colors to sRGB colors.
Texture2D<float4> lut : register(t2, space2);
SamplerState lutSampler : register(s2, space2);
// The metered view's exposure multiplier, or white for manual exposure.
Texture2D<float4> automaticExposure : register(t3, space2);
SamplerState exposureSampler : register(s3, space2);

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// ACES's reference rendering and output transforms, fitted by Stephen Hill: in and out of the ACES working space,
// around a curve of both.
float3 Aces(float3 color) {
    static const float3x3 ToAces = {
        {0.59719, 0.35458, 0.04823},
        {0.07600, 0.90834, 0.01566},
        {0.02840, 0.13383, 0.83777},
    };
    static const float3x3 FromAces = {
        {1.60475, -0.53108, -0.07367},
        {-0.10208, 1.10813, -0.00605},
        {-0.00327, -0.07276, 1.07602},
    };
    color = mul(ToAces, color);
    const float3 a = color * (color + 0.0245786) - 0.000090537;
    const float3 b = color * (0.983729 * color + 0.4329510) + 0.238081;
    return saturate(mul(FromAces, a / b));
}

// Troy Sobotka's AgX, as Benjamin Wrensch's minimal fit of it: colors are taken into a wider space whose log encoding
// a sigmoid compresses, and back, so bright saturated light turns toward white as film does instead of clipping.
float3 AgX(float3 color) {
    // Written as GLSL builds its matrices, by columns, so vectors multiply from the left.
    static const float3x3 Inset = {
        0.842479062253094, 0.0423282422610123, 0.0423756549057051,
        0.0784335999999992, 0.878468636469772, 0.0784336,
        0.0792237451477643, 0.0791661274605434, 0.879142973793104,
    };
    static const float3x3 Outset = {
        1.19687900512017, -0.0528968517574562, -0.0529716355144438,
        -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
        -0.0990297440797205, -0.0989611768448433, 1.15107367264116,
    };
    static const float MinEv = -12.47393;
    static const float MaxEv = 4.026069;
    color = mul(max(color, 1e-10), Inset);
    color = (clamp(log2(color), MinEv, MaxEv) - MinEv) / (MaxEv - MinEv);
    const float3 x2 = color * color;
    const float3 x4 = x2 * x2;
    color = 15.5 * x4 * x2 - 40.14 * x4 * color + 31.96 * x4 - 6.868 * x2 * color + 0.4298 * x2 + 0.1191 * color -
            0.00232;
    color = mul(color, Outset);
    return pow(saturate(color), 2.2);
}

static const float3 LumaWeights = float3(0.2126, 0.7152, 0.0722);
static const float MiddleGrey = 0.18;

float3 ToSrgb(float3 color) {
    return lerp(1.055 * pow(color, 1.0 / 2.4) - 0.055, color * 12.92, step(color, 0.0031308));
}

float3 FromSrgb(float3 color) {
    return lerp(pow((color + 0.055) / 1.055, 2.4), color / 12.92, step(color, 0.04045));
}

// Looks the color up in the strip, between the two blue slices it falls between.
float3 LookUp(float3 color) {
    const float size = lutSizeAndBloom.x;
    const float3 cell = saturate(color) * (size - 1.0);
    const float slice = floor(cell.b);
    const float2 inSlice = (cell.rg + 0.5) / float2(size * size, size);
    const float2 first = inSlice + float2(slice / size, 0.0);
    const float2 second = first + float2(1.0 / size, 0.0);
    return lerp(lut.SampleLevel(lutSampler, first, 0.0).rgb, lut.SampleLevel(lutSampler, second, 0.0).rgb,
                cell.b - slice);
}

float4 main(Input input) : SV_Target0 {
    const float4 light = hdr.Sample(hdrSampler, input.uv);
    const float3 glow = bloom.Sample(bloomSampler, input.uv).rgb;
    const float3 bloomed =
        lutSizeAndBloom.y > 0.5 ? lerp(light.rgb, glow, saturate(settings.w)) : light.rgb + glow * settings.w;
    const float meteredExposure = automaticExposure.SampleLevel(exposureSampler, float2(0.5, 0.5), 0.0).r;
    float3 exposed = max(bloomed, 0.0) * settings.x * meteredExposure;

    // Grading on light: white balance, contrast around middle grey in stops, so it keeps what is as bright as it,
    // then saturation.
    exposed *= balanceAndContrast.rgb;
    exposed = exp2((log2(exposed + 1e-6) - log2(MiddleGrey)) * balanceAndContrast.w + log2(MiddleGrey));
    exposed = max(lerp(dot(exposed, LumaWeights), exposed, grading.x), 0.0);

    float3 color = settings.y < 0.5 ? Aces(exposed) : settings.y < 1.5 ? AgX(exposed) : saturate(exposed);

    // The corners darken toward the vignette's strength, from where it starts.
    const float fromMiddle = length(input.uv - 0.5) * 1.41421356;
    color *= 1.0 - grading.y * smoothstep(grading.z, 1.0 + 1e-3, fromMiddle);
    // LUTs are made on displayed colors.
    if (grading.w > 0.0) {
        color = lerp(color, FromSrgb(LookUp(ToSrgb(color))), grading.w);
    }
    if (settings.z > 0.5) {
        // Noise of under a step of an 8-bit display hides the banding of smooth gradients, such as the sky's. Those
        // steps are even in sRGB, not in linear light, so the noise is added there.
        const float noise = frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715))));
        color = pow(max(pow(color, 1.0 / 2.2) + (noise - 0.5) / 255.0, 0.0), 2.2);
    }
    return float4(color, saturate(light.a));
}
