#include "spot/scene/rendering/weather.h"

#include "spot/core/io/archive.h"
#include "spot/scene/entity.h"
#include "spot/scene/rendering/clouds.h"
#include "spot/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace Spot {

namespace {

constexpr std::array<std::string_view, 5> CoverNames{"Clear", "Few", "Scattered", "Broken", "Overcast"};

// A number from 0 to 1 for the seed, the step and what it is for, the same every time.
float Random(std::uint32_t seed, std::uint32_t step, std::uint32_t purpose) {
    std::uint32_t x = seed * 0x9e3779b9u ^ step * 0x85ebca6bu ^ purpose * 0xc2b2ae35u;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x >> 8) / 16777215.0f;
}

float Smootherstep(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

} // namespace

Weather::Look Weather::GetLook(CloudCover look, std::uint32_t step) const {
    // Each time a cover comes, it looks a little different: between these, picked by the seed and the step.
    const auto between = [&](float low, float high, std::uint32_t purpose) {
        return std::lerp(low, high, Random(seed, step, purpose));
    };
    switch (look) {
    case CloudCover::Clear:
        return {
            .coverage = 0.0f, .density = 0.8f, .cumulus = 0.85f, .altocumulus = 0.0f, .cirrus = between(0.0f, 0.4f, 4)};
    case CloudCover::Few:
        return {.coverage = between(0.12f, 0.2f, 1),
                .density = 0.85f,
                .cumulus = between(0.75f, 0.95f, 2),
                .altocumulus = between(0.0f, 0.15f, 3),
                .cirrus = between(0.1f, 0.5f, 4)};
    case CloudCover::Scattered:
        return {.coverage = between(0.3f, 0.45f, 1),
                .density = 0.85f,
                .cumulus = between(0.6f, 0.9f, 2),
                .altocumulus = between(0.0f, 0.35f, 3),
                .cirrus = between(0.1f, 0.5f, 4)};
    case CloudCover::Broken:
        return {.coverage = between(0.6f, 0.75f, 1),
                .density = 0.9f,
                .cumulus = between(0.35f, 0.65f, 2),
                .altocumulus = between(0.2f, 0.5f, 3),
                .cirrus = between(0.0f, 0.4f, 4)};
    case CloudCover::Overcast:
        return {.coverage = 1.0f,
                .density = 1.0f,
                .cumulus = between(0.05f, 0.25f, 2),
                .altocumulus = between(0.5f, 0.85f, 3),
                .cirrus = 0.1f};
    }
    return {};
}

Weather::Look Weather::GetCurrentLook() const {
    const float t = Smootherstep(m_transition);
    return {.coverage = std::lerp(m_from.coverage, m_to.coverage, t),
            .density = std::lerp(m_from.density, m_to.density, t),
            .cumulus = std::lerp(m_from.cumulus, m_to.cumulus, t),
            .altocumulus = std::lerp(m_from.altocumulus, m_to.altocumulus, t),
            .cirrus = std::lerp(m_from.cirrus, m_to.cirrus, t)};
}

float Weather::GetDuration() const {
    const float low = std::max(minDuration, 1.0f);
    return std::lerp(low, std::max(maxDuration, low), Random(seed, m_step, 5));
}

void Weather::SetCover(CloudCover target) {
    cover = target;
    m_target = target;
    m_to = GetLook(target, m_step);
    m_from = m_to;
    m_transition = 1.0f;
    m_remaining = GetDuration();
    Apply();
}

void Weather::TurnTo(CloudCover target) {
    m_from = GetCurrentLook();
    m_target = target;
    m_to = GetLook(target, m_step);
    m_transition = transitionTime > 0.0f ? 0.0f : 1.0f;
    m_remaining = GetDuration();
}

Clouds* Weather::FindClouds() {
    if (Clouds* own = GetEntity().GetComponent<Clouds>(); own && own->IsEnabled()) {
        return own;
    }
    Clouds* found = nullptr;
    GetScene().ForEachComponent<Clouds>([&found](Clouds& clouds) { found = found ? found : &clouds; });
    return found;
}

void Weather::Apply() {
    Clouds* clouds = FindClouds();
    if (!clouds) {
        return;
    }
    const Look look = GetCurrentLook();
    clouds->coverage = look.coverage;
    clouds->density = look.density;
    clouds->cumulus = look.cumulus;
    clouds->altocumulus = look.altocumulus;
    clouds->cirrus = look.cirrus;
}

void Weather::OnStart() {
    // A saved scene, or a weather replicated before it started, goes on from where it was.
    if (!m_started) {
        m_started = true;
        const float remaining = m_remaining;
        SetCover(cover);
        if (remaining > 0.0f) {
            m_remaining = remaining;
        }
    }
}

void Weather::OnUpdate(float deltaTime) {
    if (!std::isfinite(deltaTime) || deltaTime < 0.0f) {
        return;
    }
    if (cover != m_target) {
        TurnTo(cover);
    }
    if (m_transition < 1.0f) {
        m_transition = transitionTime > 0.0f ? std::min(m_transition + deltaTime / transitionTime, 1.0f) : 1.0f;
    }
    if (changes) {
        m_remaining -= deltaTime;
        if (m_remaining <= 0.0f && m_transition >= 1.0f) {
            // Next to the cover it has, more often toward the middle than further out, and now and then the same.
            ++m_step;
            const auto index = static_cast<int>(cover);
            const float pick = Random(seed, m_step, 6);
            int next = index;
            if (index == 0) {
                next = pick < 0.8f ? 1 : 0;
            } else if (index == 4) {
                next = pick < 0.8f ? 3 : 4;
            } else if (pick < 0.45f) {
                next = index - 1;
            } else if (pick < 0.9f) {
                next = index + 1;
            }
            cover = static_cast<CloudCover>(next);
            TurnTo(cover);
        }
    }
    Apply();
}

void Weather::Replicate(Archive& archive) {
    archive.Field("cover", cover);
    archive.Field("target", m_target);
    archive.Field("step", m_step);
    archive.Field("transition", m_transition);
    archive.Field("remaining", m_remaining);
    archive.Field("fromCoverage", m_from.coverage);
    archive.Field("fromDensity", m_from.density);
    archive.Field("fromCumulus", m_from.cumulus);
    archive.Field("fromAltocumulus", m_from.altocumulus);
    archive.Field("fromCirrus", m_from.cirrus);
    // Where the wind carried the clouds and how they changed, so every machine shows the same ones.
    Vector2 offset;
    float time = 0.0f;
    Clouds* clouds = FindClouds();
    if (clouds) {
        offset = clouds->GetOffset();
        time = clouds->GetTime();
    }
    archive.Field("offset", offset);
    archive.Field("time", time);
    if (clouds && archive.IsLoading()) {
        clouds->SetOffset(offset);
        clouds->SetTime(time);
    }
}

void Weather::OnReplicated() {
    m_started = true;
    m_to = GetLook(m_target, m_step);
    Apply();
}

void Weather::Serialize(Archive& archive) {
    archive.Field("cover", cover, {.enumNames = CoverNames, .tooltip = "How much of the sky clouds cover, or turn to"});
    archive.Field("changes", changes, {.tooltip = "Changes to a cover next to it now and then"});
    archive.Field("minDuration", minDuration,
                  {.min = 1.0f, .max = 36000.0f, .speed = 1.0f, .tooltip = "Seconds a weather lasts at least"});
    archive.Field("maxDuration", maxDuration,
                  {.min = 1.0f, .max = 36000.0f, .speed = 1.0f, .tooltip = "Seconds a weather lasts at most"});
    archive.Field("transitionTime", transitionTime,
                  {.min = 0.0f, .max = 3600.0f, .speed = 1.0f, .tooltip = "Seconds the clouds take to change"});
    archive.Field("seed", seed, {.tooltip = "The same seed gives the same weather"});
    archive.Field("step", m_step, {.hidden = true});
    archive.Field("remaining", m_remaining, {.hidden = true});
}

} // namespace Spot
