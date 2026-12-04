#pragma once

#include "spot/scene/component.h"
#include "spot/scene/net/replicated.h"

#include <cstdint>

namespace Spot {

class Clouds;

// How much of the sky clouds cover, in the steps weather reports give it: a clear sky, a few clouds, scattered ones,
// broken (more cloud than sky), and overcast.
enum class CloudCover { Clear, Few, Scattered, Broken, Overcast };

// The weather of a scene: it turns the scene's Clouds (its entity's own, or else the first active one) from one cover
// to another over a while, so they spread, gather into sheets or break up and clear, and, when it changes on its own,
// picks a new cover now and then, next to the one it has. Each cover looks a little different each time it comes:
// more or fewer high streaks, heaped clouds or flatter ones. The clouds' altitude, size, thickness and wind stay as
// set on them.
//
//     auto& weather = sky.AddComponent<Spot::Weather>();
//     weather.cover = Spot::CloudCover::Overcast; // turns overcast over transitionTime
//     weather.changes = false;                    // and stays so
//
// On an entity with a NetworkObject, the authority's weather and clouds are what every machine shows.
class Weather final : public Component, public Replicated {
public:
    // The cover the sky has, or turns to over transitionTime after it is changed.
    CloudCover cover = CloudCover::Scattered;
    // Whether the weather changes on its own, every so often.
    bool changes = true;
    // How long, in seconds, a weather lasts at least and at most before it changes on its own.
    float minDuration = 300.0f;
    float maxDuration = 900.0f;
    // How many seconds the clouds take to turn from one cover to the next.
    float transitionTime = 120.0f;
    // What the weather turns to and how each cover looks follow from it, so the same seed gives the same weather.
    std::uint32_t seed = 1;

    // Goes straight to a cover, without turning to it.
    void SetCover(CloudCover cover);
    // How far the clouds have turned to the cover, from 0 to 1.
    float GetTransition() const { return m_transition; }
    // Seconds until the weather changes on its own.
    float GetTimeToChange() const { return m_remaining; }

    void Replicate(Archive& archive) override;
    void OnReplicated() override;

protected:
    void OnStart() override;
    void OnUpdate(float deltaTime) override;
    void Serialize(Archive& archive) override;

private:
    // What the weather sets on the clouds.
    struct Look {
        float coverage = 0.0f;
        float density = 0.85f;
        float cumulus = 0.7f;
        float altocumulus = 0.0f;
        float cirrus = 0.0f;
    };

    Look GetLook(CloudCover look, std::uint32_t step) const;
    Look GetCurrentLook() const;
    float GetDuration() const;
    void TurnTo(CloudCover target);
    Clouds* FindClouds();
    void Apply();

    CloudCover m_target = CloudCover::Scattered;
    Look m_from;
    Look m_to;
    float m_transition = 1.0f;
    float m_remaining = 0.0f;
    // How many times the weather has changed, which picks the next cover and how each looks.
    std::uint32_t m_step = 0;
    bool m_started = false;
};

} // namespace Spot
