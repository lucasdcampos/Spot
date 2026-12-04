#ifndef SPOT_WIND_HLSL
#define SPOT_WIND_HLSL

// How far the wind moves a point of a mesh that sways, in the world: sway is how far it bends a meter above its origin
// in full wind, the bend growing with the square of the height, so its foot stays put. wind is the frame's: its
// direction along X and Z, its strength, and its gusts' phase, which rolls them along it; each mesh takes them where
// it stands, and flutters a little across them.
float3 GetWindSway(float3 local, float4x4 model, float sway, float4 wind) {
    if (sway <= 0.0 || wind.z <= 0.0) {
        return float3(0.0, 0.0, 0.0);
    }
    const float height = max(local.y, 0.0);
    const float2 at = float2(model[0][3], model[2][3]);
    const float2 along = wind.xy;
    const float2 across = float2(-along.y, along.x);
    const float phase = dot(at, along) * 0.15 - wind.w;
    const float swell = 0.5 + 0.5 * sin(phase + 1.7 * sin(dot(at, across) * 0.07 + wind.w * 0.13));
    const float gust = 0.35 + 0.65 * swell * swell;
    const float flutter = sin(wind.w * 3.3 + at.x * 1.9 + at.y * 1.3 + height * 2.1) * 0.2;
    const float bend = sway * wind.z * height * height;
    return float3(along.x, 0.0, along.y) * (bend * gust) + float3(across.x, 0.0, across.y) * (bend * flutter);
}

#endif
