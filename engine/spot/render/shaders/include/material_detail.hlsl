#ifndef SPOT_MATERIAL_DETAIL_HLSL
#define SPOT_MATERIAL_DETAIL_HLSL

float GetDetailNormalFade(float2 dx, float2 dy) {
    return saturate((0.5 - sqrt(max(dot(dx, dx), dot(dy, dy)))) / 0.4);
}

void AlignDetailFrame(float3 normal, inout float3 tangent, inout float3 bitangent) {
    const float3 projected = tangent - normal * dot(normal, tangent);
    tangent = dot(projected, projected) > 1e-8 ? normalize(projected) : normalize(cross(bitangent, normal));
    const float3 crossed = normalize(cross(normal, tangent));
    bitangent = crossed * (dot(crossed, bitangent) < 0.0 ? -1.0 : 1.0);
}

float MaterialHash(float3 at) {
    return frac(sin(dot(at, float3(127.1, 311.7, 74.7))) * 43758.5453123);
}

float MaterialValueNoise(float3 at) {
    const float3 cell = floor(at);
    const float3 fraction = frac(at);
    const float3 u = fraction * fraction * (3.0 - 2.0 * fraction);
    return lerp(lerp(lerp(MaterialHash(cell), MaterialHash(cell + float3(1, 0, 0)), u.x),
                     lerp(MaterialHash(cell + float3(0, 1, 0)), MaterialHash(cell + float3(1, 1, 0)), u.x), u.y),
                lerp(lerp(MaterialHash(cell + float3(0, 0, 1)), MaterialHash(cell + float3(1, 0, 1)), u.x),
                     lerp(MaterialHash(cell + float3(0, 1, 1)), MaterialHash(cell + float3(1, 1, 1)), u.x), u.y), u.z);
}

float GetMaterialMacroVariation(float3 position, float repeatSize, float strength) {
    const float3 at = position / max(repeatSize * 8.0, 8.0);
    const float noise = 0.7 * MaterialValueNoise(at) +
                        0.3 * MaterialValueNoise(at * 2.33 + float3(17.13, 9.31, 5.77));
    return 1.0 + saturate(strength) * (noise * 2.0 - 1.0);
}

#endif
