// What the sky's clouds are made of and lit by, which clouds.frag.hlsl draws as a layer, clouds_volume.frag.hlsl as a
// volume and sky.frag.hlsl for the thin layers high above them. Include sky.hlsl first.

#include "cloud_shapes.hlsl"

cbuffer Clouds : register(b2, space3) {
    // Of the camera's rotation and projection only, which takes directions from the camera to clip space.
    float4x4 viewProjection;
    // The camera's position, and the low layer's altitude in w.
    float4 view;
    // The low clouds' coverage, density and softness, and about how wide one is, in meters.
    float4 cloudShape;
    // How far the wind has carried them along X and Z, in meters, how many clouds wide the noise's texture is, and how
    // many of its texels a cloud spans.
    float4 cloudMotion;
    float4 cloudColor;
    // The sky's light from above, which lights the clouds' shaded sides as it lights the ground.
    float4 skylight;
    // How tall the low layer is from its altitude up, in meters; the frame, which turns the noise the volume's rays
    // start with; how heaped they are; and how far a field moving at 1 m/s has moved in their noise's texture, which
    // reshapes them over time (see cloud_shapes.hlsl).
    float4 volume;
    // The light that reaches the low clouds, the sun's or the moon's, through the air down to their altitude and the
    // thin layers above them, and the direction toward it.
    float4 cloudLight;
    float4 toCloudLight;
    // The thin layers' coverage, altocumulus and cirrus, and where the wind blows on the ground (X and Z).
    float4 layers;
    // Their altitudes, in meters, and how far the wind carried them, in their noise's texture.
    float4 layerPlacement;
    // The light that reaches each, as cloudLight does, toward toCloudLight.
    float4 midLight;
    float4 highLight;
    // The light the bases of an overcast sky send down, and in w how overcast it is, which the sky's light captured for
    // the scene turns toward.
    float4 overcast;
};

static const float PlanetRadiusMeters = PlanetRadius * 1000.0;
// Clouds fade into the haze over this many meters, for an atmosphere of thickness 1.
static const float HazeDistance = 40000.0;

// The share of the light falling on a cloud of the optical depth that goes through it, straight or scattered; the rest
// comes back out the side it fell on (a two-stream approximation, for the forward scattering of water droplets).
float GetDiffuseTransmittance(float opticalDepth) {
    return 1.0 / (1.0 + 0.1125 * opticalDepth);
}

// Henyey-Greenstein, relative to scattering evenly in all directions.
float GetPhase(float cosAngle, float g) {
    const float g2 = g * g;
    return (1.0 - g2) / pow(max(1.0 + g2 - 2.0 * g * cosAngle, 1e-4), 1.5);
}

// The light that lights the low clouds, and the direction toward it.
float3 GetCloudLight(out float3 toLight) {
    toLight = toCloudLight.xyz;
    return cloudLight.rgb;
}

// What a cloud scatters toward the viewer, relative to scattering evenly: mostly forward, with a little back. Lower
// sharpness, for light scattered many times, spreads it more evenly. The forward lobe is kept broad and below a
// ceiling, so the thin edges of clouds in front of the sun glow rather than burn out into white outlines.
float GetCloudPhase(float cosAngle, float sharpness) {
    return min(lerp(GetPhase(cosAngle, 0.5 * sharpness), GetPhase(cosAngle, -0.3 * sharpness), 0.3), 4.0);
}

// The light scattered once and more inside a cloud toward the viewer, for each part of the light falling on it, when
// lightDepth of cloud lies between the point and the light: three octaves of light scattered ever more times, ever
// less dimmed and ever more evenly (Wrenninge 2013).
float GetScattering(float lightDepth, float cosAngle) {
    const float3 octaves = exp(-lightDepth * float3(1.0, 0.25, 0.0625)) * float3(1.0, 0.5, 0.3);
    const float3 phases =
        float3(GetCloudPhase(cosAngle, 1.0), GetCloudPhase(cosAngle, 0.5), GetCloudPhase(cosAngle, 0.25));
    return dot(octaves, phases);
}
