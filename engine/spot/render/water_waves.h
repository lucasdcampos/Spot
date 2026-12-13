#pragma once

#include "spot/core/math/color.h"
#include "spot/core/math/vector.h"

#include <array>
#include <cstdint>

namespace Spot {

// How a body of water looks and moves, as water.vert.hlsl and water.frag.hlsl draw it. The defaults are a calm lake;
// WaterLook::Sea() and WaterLook::Lake() give the looks of the two kinds the engine is tuned for.
struct WaterLook {
    // How fast each color is lost going through the water, per meter, linear: red goes first, which is why deep water
    // is blue, and silt or algae lose the blue too, which is why it is green or brown.
    Color absorption{0.34f, 0.075f, 0.055f, 1.0f};
    // The color of the light the water gives back by scattering, as a share of the light reaching it; deep water seen
    // from above is made of it, so it follows the sun, the sky and the night.
    Color scatterColor{0.020f, 0.058f, 0.062f, 1.0f};
    // How much suspended matter clouds the water, from 0 for clear water: what is seen through it is blurred and
    // tinted by its scatter color over about one over this many meters.
    float murkiness = 0.08f;

    // The significant wave height, in meters: the mean of the highest third of the waves, a little over the height of
    // the waves a person would call typical. A lake is some centimeters, a calm sea half a meter, a storm several.
    float waveHeight = 0.05f;
    // The length of the dominant waves, in meters; when 0, a sea's usual forty times their height.
    float wavelength = 0.0f;
    // Where the wind blows toward, in degrees from +X toward +Z, which the larger waves follow in the open sea.
    float windDirection = 0.0f;
    // Where the larger waves go near an island: when waveConvergence is 1 they all travel toward waveCenter, along X
    // and Z, so they come at every coast head-on with their crests along it, as swell bends round an island, instead of
    // toward one direction that runs along some coasts. The crests are the ellipses around the point that are
    // waveStretch times as wide along X as along Z, to follow an island that is longer than it is wide. Each wave comes
    // in groups of its own length and place, with crests that bend a little (directionSpread) so they are not rings,
    // and some groups are higher than others, as in a real sea. 0 keeps the waves going where the wind does, whole.
    Vector2 waveCenter = {0.0f, 0.0f};
    float waveStretch = 1.0f;
    float waveConvergence = 0.0f;
    // How widely waves of each length scatter around the wind's direction, from 0 for none to 1, which is a natural
    // sea, and above; the smallest waves always scatter more.
    float directionSpread = 1.0f;
    // How much crests gather, from 0 for rolling waves to 1 for sharp ones that fold into foam, above for storms.
    float choppiness = 1.0f;
    // How strong the small waves, ripples a meter long and less, are against their natural strength.
    float rippleStrength = 1.0f;
    // Speeds waves up and down in time.
    float waveSpeed = 1.0f;
    std::uint32_t seed = 1;

    // How much of the sea is white with breaking waves, from 0 to 1, and how much foam lines the shore.
    float foam = 0.0f;
    float shoreFoam = 0.0f;
    // How much what is seen through the water is bent by the waves, from 0 for none to 1, which is their natural bend.
    float refraction = 1.0f;
    // How strongly the sun's light is gathered into bright networks on what lies under the water, from 0 to 1.
    float caustics = 0.5f;
    // The meters over which the water fades out against what it meets, so no hard line shows along a shore or around
    // what stands in it.
    float edgeSoftness = 0.2f;

    // The looks the engine is tuned for: a coastal sea, deep and a little green, with whitecaps and surf; and a lake or
    // pond, murky and calm.
    static WaterLook Sea();
    static WaterLook Lake();

    // Whether the other makes the same waves, so tables made from one serve the other.
    bool HasSameWaves(const WaterLook& other) const;

    bool operator==(const WaterLook&) const = default;
};

// One wave of the sea's spectrum: Gerstner's, whose points go round in circles, which gathers the crests and spreads
// the troughs of the surface.
struct WaterWave {
    // Unit length, along X and Z.
    Vector2 direction;
    // Radians per meter.
    float wavenumber = 0.0f;
    // Meters.
    float amplitude = 0.0f;
    // How far the water goes along the wave at its crest, in meters per meter of amplitude.
    float choppiness = 0.0f;
    // Radians per second.
    float speed = 0.0f;
    // Radians.
    float phase = 0.0f;
    // For waves that converge on a point, which in the open sea come in groups of limited length, one behind another
    // and side by side, never as a front that has no end: two bands of the water cross, each given by its wavenumber
    // vector (radians per meter, along X and Z, so a band is as long as its own wavelength) and a phase. The wave is
    // strong where both bands are high, and weak or gone where either is low, which breaks it into patches of its own
    // size and place; the bands travel at the group speed. Where the bands bend the crests, by the meters in meanderA
    // and meanderB, the wave goes a little off the way to the point, differently from one patch to the next.
    Vector2 patchA;
    Vector2 patchB;
    float patchPhaseA = 0.0f;
    float patchPhaseB = 0.0f;
    float meanderA = 0.0f;
    float meanderB = 0.0f;
};

// The surface of a point of the water at a time.
struct WaterWaveSample {
    // Where the point that lies at the rest position goes: along X and Z, and up.
    Vector3 displacement;
    // How steep the surface is there, along X and Z: its height over each.
    Vector2 slope;
    // How much the surface is gathered: 1 for none, falling toward 0 where crests fold over, which is where waves
    // break and foam.
    float gathering = 1.0f;
};

// The waves of a body of water, from its look: two sets that follow one spectrum, the larger waves, which move the
// surface and gather it, and the smaller ones, ripples to centimeters, which only tilt it, so a pixel can add many
// more than a vertex can. The shaders read these tables and add the same waves in the same way, so what drives on,
// floats on or splashes the water finds it where it is drawn.
class WaterWaves {
public:
    static constexpr std::uint32_t LargeCount = 24;
    static constexpr std::uint32_t RippleCount = 24;

    WaterWaves() { Configure(WaterLook{}); }
    explicit WaterWaves(const WaterLook& look) { Configure(look); }

    // Makes the tables for the look's waves, unless they are the ones it has.
    void Configure(const WaterLook& look);

    const std::array<WaterWave, LargeCount>& GetLarge() const { return m_large; }
    const std::array<WaterWave, RippleCount>& GetRipples() const { return m_ripples; }
    // The longest and the shortest of the larger waves, which the shaders fade out by what a vertex or a pixel can
    // resolve.
    float GetLongest() const { return m_longest; }

    // The larger waves at a rest position, along X and Z, at a time in seconds.
    WaterWaveSample Sample(Vector2 position, double time) const;
    // How much the groups of one of the larger waves raise or lower it at a point, from a share of the wave to a little
    // over itself; 1 where the waves do not go to a point.
    float GetGain(std::uint32_t wave, Vector2 position, double time) const;
    // The height of the surface above a point of the world along X and Z: the point whose displacement puts it there
    // is found first. Meters above the water's rest level.
    float GetHeight(Vector2 position, double time) const;
    // The slope of the surface above the point, with the ripples as well.
    Vector2 GetSlope(Vector2 position, double time) const;

    // The phase of each wave at a time, as the shaders add it to what the position gives: its own phase less the
    // distance it travelled, and the phase at the origin, which the shader's positions are relative to. Working it out
    // here, in double precision and wrapped, keeps waves steady far from the world's origin and at any time. The phases
    // of the two bands of each of the larger waves' groups, which the shader adds to what their wavenumbers give, go to
    // patches when it is not null.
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
