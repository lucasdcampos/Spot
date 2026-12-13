// Copies a single-sample color texture of the same size into the target, pixel for pixel.
Texture2D<float4> source : register(t0, space2);
SamplerState sourceSampler : register(s0, space2);

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(Input input) : SV_Target0 {
    return source.Load(int3(int2(input.position.xy), 0));
}
