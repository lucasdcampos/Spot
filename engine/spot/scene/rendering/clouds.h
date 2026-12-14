#pragma once

#include "spot/core/math/color.h"
#include "spot/core/math/vector.h"
#include "spot/render/sky_data.h"
#include "spot/scene/component.h"

namespace Spot {

// Clouds over the scene's Sky, which the wind carries across it and which change shape as they go. How much of the sky
// the low ones cover, of what kind they are, how high and how large, how soft their edges are, how much of it the thin
// layers above them cover and how the wind blows are set on the component, in the scene, like any other: a game only
// adds it beside its sky. The low clouds are not all alike: each has its own height, size and base, so some are small
// and low, a few tower, and their bases are not level. They stay where they are in the world as the camera moves, and
// can be flown over and, drawn as a volume (Renderer3DConfig::volumetricClouds), through.
//
//     auto& sky = scene.CreateEntity("Sky");
//     sky.AddComponent<Spot::Sky>();
//     auto& clouds = sky.AddComponent<Spot::Clouds>();
//     clouds.coverage = 0.6f;
//     clouds.windSpeed = 20.0f;
//
// The sky lights them with its sun, through the air, so they redden at sunset and darken at night, where they hide the
// stars. Only the first active one of a scene is drawn. A Weather component changes them over time, between a clear
// and an overcast sky. See SkyClouds.
class Clouds final : public Component {
public:
    // From 0, a clear sky, to 1, overcast.
    float coverage = 0.45f;
    // How opaque their thick parts are, from 0 to 1.
    float density = 0.85f;
    // In meters: the layer's altitude above the ground (Y 0) and about how wide a cloud is. Each cloud has its own
    // size and its own base, between the altitude and a share of the thickness above it, so they are not level.
    float height = 1200.0f;
    float size = 600.0f;
    // How tall the tallest heaps rise from their altitude, in meters; most are lower.
    float thickness = 1000.0f;
    // From 0, crisp edges, to 1, wispy.
    float softness = 0.35f;
    // From 0, flat sheets (stratus and stratocumulus), to 1, separate heaps (cumulus); varies across the sky.
    float cumulus = 0.7f;
    // How much of the sky the thin layers high above them cover, from 0 to 1: patches of small puffs at mid levels,
    // which join into a gray veil as they spread (altocumulus and altostratus), and streaks of ice higher still
    // (cirrus).
    float altocumulus = 0.15f;
    float cirrus = 0.3f;
    // Where the wind blows, on the ground (its Y plays no part), and how fast, in meters per second.
    Vector3 windDirection = {1.0f, 0.0f, 0.35f};
    float windSpeed = 12.0f;
    Color color = Color::White;

    // How far the wind has carried them, in meters along X and Z; it moves on as the scene updates.
    Vector2 GetOffset() const { return m_offset; }
    void SetOffset(Vector2 offset) { m_offset = offset; }
    // Seconds they have been changing shape for; it moves on as the scene updates.
    float GetTime() const { return m_time; }
    void SetTime(float time) { m_time = time; }
    // What the sky draws for them now.
    SkyClouds GetSkyClouds() const;
    // How overcast they leave the sky, from 0 to 1 (see GetCloudOvercast()), for what else the weather changes, such as
    // fog.
    float GetOvercast() const { return GetCloudOvercast(GetSkyClouds()); }

protected:
    void OnUpdate(float deltaTime) override;
    void Serialize(Archive& archive) override;

private:
    Vector2 m_offset;
    float m_time = 0.0f;
};

} // namespace Spot
