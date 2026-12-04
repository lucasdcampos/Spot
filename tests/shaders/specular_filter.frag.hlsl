#include "specular_filter.hlsl"

cbuffer Filter : register(b0, space3) {
    float4 settings;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(Input input) : SV_Target0 {
    const float angle = input.uv.x * settings.y + settings.z;
    const float3 normal = float3(sin(angle), cos(angle), 0.0);
    const float filtered = FilterSpecularRoughness(settings.x, GetSpecularNormalVariance(normal), settings.w);
    return float4(filtered, filtered, filtered, 1.0);
}
