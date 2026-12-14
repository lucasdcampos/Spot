#pragma once

#include "spot/core/math/angles.h"
#include "spot/core/math/color.h"
#include "spot/core/math/vector.h"

namespace Spot {

// Clouds over the land, lit as the sky is: white by day, glowing red at sunset, dark gray against the stars at night.
// The low clouds lie at an altitude above the ground, curving down with the planet toward the horizon, where they fade
// into the haze, and are drawn from wherever the camera is: under them, hidden by what is nearer, or above them,
// hiding the ground. They are heaped cumulus, sheets of stratocumulus and stratus, or a mix, gathered in some regions
// and sparse in others, each with its own size, height and base. With Renderer3DConfig::volumetricClouds, the main view
// draws them as a volume, up to thickness tall from their altitude, which a camera can fly through; otherwise, and in
// reflections, they are a layer at their altitude, lit as though it had the volume's depth. Thin layers far above them,
// of rounded puffs or veils and of fibers of ice, are drawn with the sky in every view. Their shapes are noise, so they
// need no texture; moving offset makes them drift, and time makes them change shape as they go.
struct SkyClouds {
    // How much of the sky the low clouds cover, from 0, a clear sky, to 1, overcast.
    float coverage = 0.0f;
    // How opaque their thick parts are, from 0 to 1.
    float density = 0.9f;
    // How high the layer is above the ground (Y 0), and about how wide a cloud is, in meters. Each cloud has its own
    // size and its own base above the altitude, so they are not level.
    float height = 1200.0f;
    float size = 600.0f;
    // How tall the layer is, from its altitude up, in meters: the tallest heaps rise this high, and most are lower.
    float thickness = 1000.0f;
    // How blurred their edges are, from 0, crisp, to 1, wispy.
    float softness = 0.35f;
    // How heaped they are, from 0, flat sheets (stratus, stratocumulus), to 1, separate cumulus that rise as tall as
    // thickness where they gather. Varies across the sky around this.
    float cumulus = 0.7f;
    // How much of the sky the thin layers high above them cover, from 0 to 1: at mid levels, patches of rounded puffs
    // that join into a gray veil as they spread (altocumulus, altostratus), and higher, fibers of ice drawn out by the
    // wind (cirrus).
    float altocumulus = 0.0f;
    float cirrus = 0.0f;
    // How far the wind has carried them, in meters along X and Z.
    Vector2 offset = {};
    // Seconds they have been changing for: as it goes on, they grow, merge and break up while they drift, and their
    // billows churn.
    float time = 0.0f;
    // Where the wind blows, on the ground: streaks lie along it and tall clouds lean with it.
    Vector2 windDirection = {1.0f, 0.0f};
    // Multiplies the light they get, white by default.
    Color color = Color::White;

    bool operator==(const SkyClouds&) const = default;
};

// What the sky shows once the sun has set: stars, which turn with the sky and twinkle, and a moon opposite the sun,
// which rises as it sets. Both fade in as the sun goes down and are hidden by clouds. The moon also lights the scene
// when the sky does, casting the shadows in the sun's place and brightening the sky around it.
struct SkyNight {
    // How bright the stars are; 0 hides them.
    float starBrightness = 1.0f;
    // How many there are, from 0 to 1.
    float starDensity = 0.5f;
    // The axis the night sky turns around, and how far it has turned, in radians: a sun crossing from east (+X) to
    // west turns around Z, and a whole day is a whole turn.
    Vector3 starAxis = {0.0f, 0.0f, 1.0f};
    float starRotation = 0.0f;
    // Seconds that drive the stars' twinkling.
    float time = 0.0f;
    // The moon's angular radius, in radians, and its brightness, which scales the light it casts too; a size of 0 hides
    // it, and its light.
    float moonSize = ToRadians(1.6f);
    float moonBrightness = 1.0f;

    bool operator==(const SkyNight&) const = default;
};

// A sky for Renderer3D::DrawSky(): an atmosphere lit by the sun, which it scatters into a blue sky by day and red
// sunsets, with the sun's disc in it and the ground below the horizon. Colors are linear.
struct SkyData {
    // Without a sun, nothing lights the atmosphere and the sky is black, as at night.
    bool hasSun = true;
    // The direction sunlight travels in, like LightData::direction. As the sun nears the horizon, its light crosses
    // more air and the sky reddens; below it, the sky darkens.
    Vector3 sunDirection = {-0.4f, -1.0f, -0.6f};
    Color sunColor = Color::White;
    float sunIntensity = 1.0f;
    // The angular radius of the sun's disc, in radians; 0 hides the sun. The real sun's is about a quarter of a degree.
    // Its light is spread over the disc, so a larger sun is fainter for its size and lights the scene as much, while it
    // softens shadows more the farther they fall from what casts them.
    float sunSize = ToRadians(0.54f);
    // How much air the light crosses: more makes the sky hazier and paler and its sunsets redder.
    float atmosphereThickness = 1.0f;
    // Multiplies the color the air scatters, the blue of a clear sky.
    Color skyTint = Color::White;
    // The color of the ground seen below the horizon, which the sun and sky light like a surface of the scene, seen
    // through the haze near the horizon: a neutral gray by default.
    Color groundColor = {0.2f, 0.2f, 0.21f};
    // Faint light the sky keeps where neither sunlight nor moonlight reaches it, as from the stars, so moonless nights
    // are not pitch black. It also lights the scene.
    Color nightColor = {0.004f, 0.006f, 0.014f};
    // Brightens or darkens the whole sky.
    float exposure = 1.0f;
    // Whether the sky lights the scene, with its sun and its ambient light, or is only drawn.
    bool lightsScene = true;
    // Scales the light the sky casts on the scene, diffuse and reflected; 0 leaves only the sun.
    float ambientIntensity = 1.0f;
    // Whether the sun casts shadows when it lights the scene; see LightData::castsShadows.
    bool sunCastsShadows = true;
    // Drawn only, without changing how the sky lights the scene.
    SkyClouds clouds = {};
    SkyNight night = {};

    bool operator==(const SkyData&) const = default;
};

// How overcast the clouds leave the sky, from 0, clear or with scattered clouds, to 1, overcast: how much of the light
// from above comes from the gray bases of clouds rather than the blue sky. The sky's light on the scene turns gray with
// it, and the clouds' shade deepens.
float GetCloudOvercast(const SkyClouds& clouds);

// The exposure a camera would choose under the sky, as TonemapSettings::exposure takes it: about 1 under a high sun of
// intensity 1, more as the light dims at sunset and much more at night, though less than would make the night as
// bright as the day, so it still looks like night as eyes see it.
float GetSkyExposure(const SkyData& sky);

} // namespace Spot
