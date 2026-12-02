#include "spot/scene/rendering/rendering_settings.h"

#include "spot/core/io/archive.h"
#include "spot/scene/rendering/scene_renderer.h"

#include <algorithm>
#include <cmath>
#include <array>

namespace Spot {

void RenderingSettings::Serialize(Archive& archive) {
    static constexpr std::array<std::string_view, 3> Operators = {"ACES", "AgX", "Linear"};
    archive.Field("tonemapper", tonemapping.op,
                  {.enumNames = Operators, .tooltip = "Without a PostProcessing component"});
    archive.Field("exposure", tonemapping.exposure, {.min = 0.0f, .max = 16.0f, .speed = 0.01f});
    archive.Field("dither", tonemapping.dither, {.tooltip = "Hides the banding of smooth gradients"});
    archive.Field("bloomIntensity", bloom.intensity, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("bloomThreshold", bloom.threshold, {.min = 0.0f, .max = 16.0f, .speed = 0.01f});
    archive.Field("bloomScatter", bloom.scatter, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
    archive.Field("bloomConservesEnergy", bloom.conserveEnergy,
                  {.tooltip = "All light glows, as through a lens, and the glow takes its share of the image"});
    archive.Field("contrast", grading.contrast, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("saturation", grading.saturation, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("temperature", grading.temperature, {.min = -1.0f, .max = 1.0f, .speed = 0.01f});
    archive.Field("tint", grading.tint, {.min = -1.0f, .max = 1.0f, .speed = 0.01f});
    archive.Field("vignette", grading.vignette, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
    archive.Field("vignetteStart", grading.vignetteStart, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
    archive.Field("fxaa", fxaa,
                  {.tooltip = "Smooths the edges multisampling does not reach, softening the image a little"});
    archive.Field("temporalAntialiasing", temporalAntialiasing,
                  {.tooltip = "Accumulates jittered frames, steadying shimmering highlights and foliage"});
    archive.Field("temporalHistoryWeight", temporal.historyWeight,
                  {.min = 0.0f, .max = 0.98f, .speed = 0.01f, .tooltip = "Higher is steadier, lower responds faster"});
    archive.Field("temporalSharpness", temporal.sharpness, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
    archive.Field("screenReflections", screenReflections.enabled,
                  {.tooltip = "Reflects what the screen shows on smooth surfaces; needs temporal antialiasing"});
    archive.Field("screenReflectionRoughness", screenReflections.maxRoughness,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "Rougher surfaces reflect probes and the sky"});
    archive.Field("screenReflectionDistance", screenReflections.maxDistance,
                  {.min = 0.0f, .max = 1000.0f, .speed = 0.1f});
    archive.Field("screenReflectionThickness", screenReflections.thickness,
                  {.min = 0.001f, .max = 10.0f, .speed = 0.01f});
    archive.Field("screenReflectionSteps", screenReflections.steps, {.min = 1.0f, .max = 32.0f});
    archive.Field("msaaSamples", msaaSamples,
                  {.min = 1.0f, .max = 8.0f, .tooltip = "Samples per pixel: 1, 2, 4 or 8, as the GPU allows"});
    archive.Field(
        "shadowMapSize", shadowMapSize,
        {.min = 0.0f, .max = 8192.0f, .tooltip = "Pixels of each cascade of the sun's shadows; 0 turns them off"});
    archive.Field("shadowCascadeCount", shadowCascadeCount, {.min = 1.0f, .max = 4.0f});
    archive.Field("shadowDistance", shadowDistance,
                  {.min = 1.0f, .max = 10000.0f, .speed = 0.5f, .tooltip = "How far from the camera shadows reach"});
    archive.Field(
        "localShadowMapSize", localShadowMapSize,
        {.min = 0.0f, .max = 4096.0f, .tooltip = "Pixels of each point and spot light shadow; 0 turns them off"});
    archive.Field("gpuCulling", gpuCulling,
                  {.tooltip = "Culls the scene's meshes on the GPU, for scenes of many objects"});
    archive.Field("depthPrepass", depthPrepass,
                  {.tooltip = "Draws the depth of the meshes first, so each pixel is shaded once"});
    archive.Field("ambientOcclusion", ambientOcclusion.enabled,
                  {.tooltip = "Darkens the light from all around in creases and corners"});
    archive.Field(
        "ambientOcclusionRadius", ambientOcclusion.radius,
        {.min = 0.01f, .max = 10.0f, .speed = 0.01f, .tooltip = "How far apart surfaces still darken each other"});
    archive.Field("ambientOcclusionIntensity", ambientOcclusion.intensity, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("ambientOcclusionSlices", ambientOcclusion.slices, {.min = 1.0f, .max = 4.0f});
    archive.Field("ambientOcclusionSteps", ambientOcclusion.steps, {.min = 1.0f, .max = 8.0f});
    archive.Field("ambientOcclusionThickness", ambientOcclusion.thickness,
                  {.min = 0.001f, .max = 10.0f, .speed = 0.01f});
    archive.Field("ambientOcclusionHalfResolution", ambientOcclusion.halfResolution,
                  {.tooltip = "Works ambient occlusion out at half resolution, for about a quarter of its cost"});
    archive.Field("contactShadows", ambientOcclusion.contactShadows);
    archive.Field("contactShadowLength", ambientOcclusion.contactLength, {.min = 0.0f, .max = 2.0f, .speed = 0.01f});
    archive.Field("contactShadowThickness", ambientOcclusion.contactThickness,
                  {.min = 0.001f, .max = 1.0f, .speed = 0.001f});
    archive.Field("contactShadowSteps", ambientOcclusion.contactSteps, {.min = 1.0f, .max = 16.0f});
    archive.Field("volumetricClouds", volumetricClouds,
                  {.tooltip = "Draws clouds as a volume to fly through, rather than as a layer"});
    archive.Field(
        "skyOcclusionSize", skyOcclusionSize,
        {.min = 0.0f,
         .max = 4096.0f,
         .tooltip = "Pixels of the map that keeps the sky's light out of what is under cover; 0 turns it off"});
    archive.Field("skyOcclusionDistance", skyOcclusionDistance,
                  {.min = 1.0f, .max = 10000.0f, .speed = 0.5f, .tooltip = "How far from the camera it reaches"});
    archive.Field("renderScale", renderScale,
                  {.min = 0.25f,
                   .max = 1.0f,
                   .speed = 0.01f,
                   .tooltip = "The share of the window's size the scene is drawn at; lower is faster and softer"});
    archive.Field("irradianceProbesPerFrame", irradianceProbesPerFrame,
                  {.min = 1.0f, .max = 16.0f, .tooltip = "Irradiance volume probes captured each frame they need it"});
    if (archive.IsLoading()) {
        grading.lut = nullptr;
    }
}

RenderingSettings RenderingSettings::MaximumQuality() {
    RenderingSettings settings;
    settings.msaaSamples = 8;
    settings.temporalAntialiasing = true;
    // Reflections and ambient occlusion keep their default steps: their maximums cost twice as much for little that
    // shows once temporal antialiasing has filtered them.
    settings.screenReflections.enabled = true;
    settings.shadowMapSize = 4096;
    settings.shadowCascadeCount = 4;
    settings.shadowDistance = 120.0f;
    settings.localShadowMapSize = 1024;
    settings.skyOcclusionSize = 1024;
    settings.skyOcclusionDistance = 128.0f;
    return settings;
}

void RenderingSettings::Apply(SceneRendererConfig& config) const {
    config.tonemapping = tonemapping;
    config.bloom = bloom;
    config.grading = grading;
    config.grading.lut = nullptr;
    config.fxaa = fxaa;
    config.temporalAntialiasing = temporalAntialiasing;
    config.temporalSettings = temporal;
    config.screenReflections = screenReflections;
    config.sampleCount = std::clamp(msaaSamples, 1u, 8u);
    config.shadowMapSize = shadowMapSize;
    config.shadowCascadeCount = std::clamp(shadowCascadeCount, 1u, 4u);
    config.shadowDistance = std::max(shadowDistance, 1.0f);
    config.localShadowMapSize = localShadowMapSize;
    config.gpuCulling = gpuCulling;
    config.depthPrepass = depthPrepass;
    config.ambientOcclusion = ambientOcclusion;
    config.volumetricClouds = volumetricClouds;
    config.skyOcclusionSize = skyOcclusionSize;
    config.skyOcclusionDistance = std::max(skyOcclusionDistance, 1.0f);
    config.irradianceProbesPerFrame = std::max(irradianceProbesPerFrame, 1u);
    config.renderScale = std::isfinite(renderScale) ? std::clamp(renderScale, 0.25f, 1.0f) : 1.0f;
}

} // namespace Spot
