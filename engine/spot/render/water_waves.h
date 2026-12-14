#pragma once

#include "spot/core/math/color.h"
#include "spot/core/math/vector.h"

#include <array>
#include <cstdint>

namespace Spot {

struct WaterLook {
    // Per-meter linear color absorption.
    Color absorption{0.34f, 0.075f, 0.055f, 1.0f};
    Color scatterColor{0.020f, 0.058f, 0.062f, 1.0f};
    float murkiness = 0.08f;

    // Significant wave height in meters; wavelength = 0 defaults to 40 * waveHeight.
    float waveHeight = 0.05f;
    float wavelength = 0.0f;
    // Degrees from +X toward +Z.
    float windDirection = 0.0f;
    // Island convergence: at waveConvergence = 1, waves bend toward waveCenter in ellipses stretched along X by waveStretch.
    Vector2 waveCenter = {0.0f, 0.0f};
    float waveStretch = 1.0f;
    float waveConvergence = 0.0f;
    float directionSpread = 1.0f;
    float choppiness = 1.0f;
    float rippleStrength = 1.0f;
    float waveSpeed = 1.0f;
    std::uint32_t seed = 1;

    float foam = 0.0f;
    float shoreFoam = 0.0f;
    float refraction = 1.0f;
    float caustics = 0.5f;
    float edgeSoftness = 0.2f;

    static WaterLook Sea();
    static WaterLook Lake();

    bool HasSameWaves(const WaterLook& other) const;

    bool operator==(const WaterLook&) const = default;
};

struct WaterWave {
    Vector2 direction;
    float wavenumber = 0.0f; // rad/m
    float amplitude = 0.0f;  // m
    float choppiness = 0.0f;
    float speed = 0.0f;      // rad/s
    float phase = 0.0f;      // rad
    // Two crossing group-speed bands (wavenumber vectors + phases) that break converging waves into finite patches.
    Vector2 patchA;
    Vector2 patchB;
    float patchPhaseA = 0.0f;
    float patchPhaseB = 0.0f;
    float meanderA = 0.0f;
    float meanderB = 0.0f;
};

struct WaterWaveSample {
    Vector3 displacement;
    Vector2 slope;
    // 1 when flat, falling toward 0 where crests fold and foam.
    float gathering = 1.0f;
};

// Shared CPU/shader Gerstner spectrum: large waves displace vertices, ripples only tilt normals.
class WaterWaves {
public:
    static constexpr std::uint32_t LargeCount = 24;
    static constexpr std::uint32_t RippleCount = 24;

    WaterWaves() { Configure(WaterLook{}); }
    explicit WaterWaves(const WaterLook& look) { Configure(look); }

    void Configure(const WaterLook& look);

    const std::array<WaterWave, LargeCount>& GetLarge() const { return m_large; }
    const std::array<WaterWave, RippleCount>& GetRipples() const { return m_ripples; }
    float GetLongest() const { return m_longest; }

    WaterWaveSample Sample(Vector2 position, double time) const;
    float GetGain(std::uint32_t wave, Vector2 position, double time) const;
    // Solves for the rest position that displaces to (position.x, position.y); returns meters above rest level.
    float GetHeight(Vector2 position, double time) const;
    Vector2 GetSlope(Vector2 position, double time) const;

    // Computes double-precision wrapped wave phases relative to origin so waves stay steady at large coordinates/times.
    void GetPhases(Vector2 origin, double time, std::array<float, LargeCount>& large,
                   std::array<float, RippleCount>& ripples, std::array<Vector2, LargeCount>* patches = nullptr) const;

private:
    WaterLook m_look;
    std::array<WaterWave, LargeCount> m_large;
    std::array<WaterWave, RippleCount> m_ripples;
    float m_longest = 1.0f;
    bool m_ready = false;
};

} // namespace Spot
