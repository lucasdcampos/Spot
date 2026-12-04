#include "spot/scene/rendering/post_processing.h"

#include "spot/assets/asset_archive.h"
#include "spot/core/io/archive.h"
#include "spot/scene/rendering/sky.h"
#include "spot/scene/scene.h"

#include <array>
#include <string_view>

namespace Spot {

TonemapSettings PostProcessing::GetTonemapping() const {
    return {.op = tonemapper, .exposure = exposure};
}

TonemapSettings PostProcessing::GetTonemapping(std::span<Scene* const> scenes) const {
    TonemapSettings settings = GetTonemapping();
    if (!autoExposure) {
        return settings;
    }
    const Sky* sky = nullptr;
    for (Scene* scene : scenes) {
        scene->ForEachComponent<Sky>([&sky](const Sky& found) { sky = sky ? sky : &found; });
    }
    if (sky) {
        settings.exposure *= GetSkyExposure(sky->GetSkyData());
    }
    return settings;
}

BloomSettings PostProcessing::GetBloom() const {
    return {.intensity = bloomIntensity,
            .threshold = bloomThreshold,
            .scatter = bloomScatter,
            .conserveEnergy = bloomConservesEnergy};
}

GradingSettings PostProcessing::GetGrading() const {
    return {.contrast = contrast,
            .saturation = saturation,
            .temperature = temperature,
            .tint = tint,
            .vignette = vignette,
            .vignetteStart = vignetteStart,
            .lut = lut.Get(),
            .lutContribution = lutContribution};
}

const PostProcessing* PostProcessing::Find(std::span<Scene* const> scenes) {
    const PostProcessing* found = nullptr;
    for (Scene* scene : scenes) {
        scene->ForEachComponent<PostProcessing>(
            [&found](const PostProcessing& look) { found = found ? found : &look; });
    }
    return found;
}

void PostProcessing::Serialize(Archive& archive) {
    static constexpr std::array<std::string_view, 3> Operators = {"ACES", "AgX", "Linear"};
    archive.Field("tonemapper", tonemapper,
                  {.enumNames = Operators, .tooltip = "How light beyond what the display shows is brought within it"});
    archive.Field("exposure", exposure,
                  {.min = 0.0f, .max = 16.0f, .speed = 0.01f, .tooltip = "Multiplies the light; 2 is a stop brighter"});
    archive.Field("autoExposure", autoExposure,
                  {.tooltip = "Meters scene luminance and adapts exposure, with exposure compensation on top"});
    archive.Field("minExposure", exposureSettings.minExposure,
                  {.min = 0.0001f, .max = 64.0f, .speed = 0.01f, .tooltip = "Darkest automatic exposure multiplier"});
    archive.Field("maxExposure", exposureSettings.maxExposure,
                  {.min = 0.0001f, .max = 64.0f, .speed = 0.01f, .tooltip = "Brightest automatic exposure multiplier"});
    archive.Field(
        "lightAdaptation", exposureSettings.lightAdaptation,
        {.min = 0.0f, .max = 20.0f, .speed = 0.1f, .tooltip = "Adaptation rate when entering brighter light"});
    archive.Field("darkAdaptation", exposureSettings.darkAdaptation,
                  {.min = 0.0f, .max = 20.0f, .speed = 0.1f, .tooltip = "Adaptation rate when entering darkness"});
    archive.Field("exposureLowPercentile", exposureSettings.lowPercentile,
                  {.min = 0.0f, .max = 0.99f, .speed = 0.01f, .tooltip = "Darkest histogram fraction excluded"});
    archive.Field("exposureHighPercentile", exposureSettings.highPercentile,
                  {.min = 0.01f, .max = 1.0f, .speed = 0.01f, .tooltip = "Brightest retained histogram percentile"});
    archive.Field(
        "exposureCenterWeight", exposureSettings.centerWeight,
        {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How strongly metering favors the image center"});
    archive.Field("bloomIntensity", bloomIntensity,
                  {.min = 0.0f, .max = 4.0f, .speed = 0.01f, .tooltip = "How much glow is added; 0 turns bloom off"});
    archive.Field("bloomThreshold", bloomThreshold,
                  {.min = 0.0f, .max = 16.0f, .speed = 0.01f, .tooltip = "Light below this does not glow"});
    archive.Field(
        "bloomScatter", bloomScatter,
        {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "From a tight glow to one over the whole image"});
    archive.Field("bloomConservesEnergy", bloomConservesEnergy,
                  {.tooltip = "All light glows, as through a lens, and the glow takes its share of the image; use an "
                              "intensity of a few hundredths"});
    archive.Field("contrast", contrast, {.min = 0.0f, .max = 4.0f, .speed = 0.01f, .tooltip = "Around middle grey"});
    archive.Field("saturation", saturation, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("temperature", temperature,
                  {.min = -1.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "From cooler to warmer light"});
    archive.Field("tint", tint, {.min = -1.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "From greener to more magenta"});
    archive.Field("vignette", vignette,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How dark the corners get"});
    archive.Field("vignetteStart", vignetteStart,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "From the middle (0) to the corners (1)"});
    archive.Field("lut", lut, {.tooltip = "A color cube as a strip of slices, imported as data rather than color"});
    archive.Field("lutContribution", lutContribution, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
}

} // namespace Spot
