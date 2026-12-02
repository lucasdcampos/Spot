// Copies a single-sample depth texture of the same size into the depth target, pixel for pixel.
Texture2D<float> source : register(t0, space2);
SamplerState sourceSampler : register(s0, space2);

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float main(Input input) : SV_Depth {
    return source.Load(int3(int2(input.position.xy), 0));
}
