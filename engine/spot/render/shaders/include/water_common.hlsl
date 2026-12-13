// What the water's shaders share: the look it is drawn with, the textures it reads in the lit pass's free slots, and how
// the water takes light. It draws over the opaque scene (see CustomSurface::DrawsOverScene()), reading what was drawn
// and how deep it is.
#ifndef SPOT_WATER_COMMON_HLSL
#define SPOT_WATER_COMMON_HLSL

#include "surface_lighting.hlsl"

// The scene's color, with the mip levels that blur it; the depth of what is opaque; the ripple grids around the camera,
// near and wide, which hold height, foam and slope along X and Z; and noise, whose channels are smooth, cellular,
// ridged and smooth again. The ripples and the noise repeat.
#define WATER_SCENE_COLOR surfaceTexture0
#define WATER_SCENE_COLOR_SAMPLER surfaceSampler0
#define WATER_SCENE_DEPTH surfaceTexture1
#define WATER_NEAR_RIPPLES surfaceTexture2
#define WATER_NEAR_RIPPLES_SAMPLER surfaceSampler2
#define WATER_FAR_RIPPLES surfaceTexture3
#define WATER_FAR_RIPPLES_SAMPLER surfaceSampler3
#define WATER_NOISE surfaceTexture4
#define WATER_NOISE_SAMPLER surfaceSampler4

#define WATER_RIPPLES 24

cbuffer WaterLook : register(b1, space3) {
    // How fast each color is lost per meter, and in w how murky the water is.
    float4 waterAbsorption;
    // The color of the light the water scatters back, and in w how strongly waves bend what is seen through it.
    float4 waterScatter;
    // How much of the sea is whitecaps and how much foam lines the shore, how strong caustics are, and the meters the
    // water fades out over where it meets something.
    float4 waterSettings;
    // The time in seconds, how strongly ripples tilt the surface, the water's level, and 1 when the camera is under it.
    float4 waterTimes;
    // The point the waves' positions are relative to, along X and Z, and the direction of the wind.
    float4 waterOrigin;
    // The ripple grids: the middle of each along X and Z, one over its size and 1 when it holds anything.
    float4 nearGrid;
    float4 farGrid;
    // How strongly each grid tilts the surface, how much foam it adds, and the wave height.
    float4 gridGains;
    // The view's projection, and its inverse, which turn what is on the screen into the world and back.
    float4x4 waterViewProjection;
    float4x4 inverseViewProjection;
    // The ripples, as the vertex shader's waves: direction, wavenumber, amplitude; then phase.
    float4 rippleA[WATER_RIPPLES];
    float4 rippleB[WATER_RIPPLES];
};

// The light reflected at normal incidence by water, whose index of refraction is 1.33.
static const float WaterReflectance = 0.02;
static const float WaterPi = 3.14159265;

float3 GetWaterPosition(float2 pixel, float depth) {
    const float2 uv = pixel / clusterDepth.zw;
    const float4 world = mul(inverseViewProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return world.xyz / world.w;
}

float GetWaterSceneDepth(int2 pixel) {
    return WATER_SCENE_DEPTH.Load(int3(clamp(pixel, int2(0, 0), int2(clusterDepth.zw) - 1), 0)).r;
}

// What a ripple grid holds at a point: height, foam, and slope along X and Z, faded out toward the grid's edges, where
// it was calmed so the grid's far side does not show through.
float4 SampleWaterRipples(Texture2D<float4> grid, SamplerState gridSampler, float4 place, float2 position) {
    if (place.w < 0.5) {
        return 0.0;
    }
    const float2 offset = abs(position - place.xy) * place.z;
    const float inside = 1.0 - smoothstep(0.36, 0.46, max(offset.x, offset.y));
    if (inside <= 0.0) {
        return 0.0;
    }
    return grid.SampleLevel(gridSampler, position * place.z, 0.0) * inside;
}

// The sun's light that reaches the bottom, from 0 to 1 and more: its strength, the clouds' shade and how high it is.
float GetWaterSunLight(float3 position) {
    if (lightCount.x == 0) {
        return 0.0;
    }
    const Light sun = lights[0];
    const float3 toLight = -sun.directionAndRange.xyz;
    return saturate(dot(sun.color.rgb, float3(0.3, 0.59, 0.11)) * 0.12) * GetCloudShadow(position, toLight) *
           saturate(toLight.y * 2.0);
}

// How the sun's light is gathered by the waves into bright, shifting networks on what lies under them: two ridged
// patterns of different sizes crossing and drifting, so the lines move through one another as they do.
float GetWaterCaustics(float2 position) {
    const float time = waterTimes.x;
    const float a = WATER_NOISE.SampleLevel(WATER_NOISE_SAMPLER, position * 0.23 + float2(0.031, 0.017) * time, 0.0).b;
    const float b = WATER_NOISE.SampleLevel(WATER_NOISE_SAMPLER, position * 0.31 - float2(0.021, -0.037) * time + 0.43, 0.0).b;
    const float c = WATER_NOISE.SampleLevel(WATER_NOISE_SAMPLER, position * 0.57 + float2(-0.045, 0.028) * time + 0.17, 0.0).b;
    return pow(saturate(a * b * 1.0 + 0.45 * b * c), 2.0) * 7.0;
}

// The color of the water's body from within and above: what its scattering gives back to the eye, lit by the sky
// and the sun that reach it, as light that has come down through the surface.
float3 GetWaterBodyLight(float3 position, float2 pixel) {
    SurfacePoint surface;
    surface.position = position;
    surface.normal = float3(0.0, 1.0, 0.0);
    surface.pixel = pixel;
    surface.doubleSided = false;
    surface.roughness = 1.0;
    surface.reflectance = 0.0;
    const SurfaceLight light = LightSurface(surface, 0.0, 0.0, 0.0, false);
    // Light going down through the surface spreads the sun's light about, as it is scattered along the way.
    return light.diffuse * 0.8 + light.surroundings * 1.2;
}

#endif
