#include "spot/render/water_waves.h"

#include <algorithm>
#include <cmath>

namespace Spot {

namespace {

constexpr float Gravity = 9.81f;
// The wavenumber at which surface tension matters as much as gravity: shorter waves, ripples, travel faster as they
// get shorter.
constexpr float CapillaryWavenumber = 363.0f;
constexpr double TwoPi = 6.283185307179586;
constexpr float Pi = 3.14159265358979f;
// How far the water goes along a wave at its crest, in meters per meter of its steepness, when it is as gathered as a
// sea is, so that folding crests show among the highest of them.
constexpr float GatheringPerWave = 0.12f;
// What the groups of a wave that goes to a point do to its height, as water.vert.hlsl does: where both of its bands are
// high it is GroupGain times itself, and where either is low a share (GroupFloor) of that. The gain is chosen so the
// groups keep the wave's energy, the mean of its square being 1.
constexpr float GroupFloor = 0.3f;
constexpr float GroupGain = 1.58f;

float Hash01(std::uint32_t seed, std::uint32_t index, std::uint32_t salt) {
    std::uint32_t h = seed * 747796405u + index * 2891336453u + salt * 277803737u + 12345u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h = (h >> 22u) ^ h;
    return static_cast<float>(h >> 8) / 16777216.0f;
}

float Smooth01(float from, float to, float value) {
    const float t = std::clamp((value - from) / std::max(to - from, 1e-6f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// How much of a spectrum's energy a wave of the length carries, a band at a time: the sea's fully developed spectrum,
// whose waves shorter than its peak have the same steepness, and longer ones are cut off.
float GetSpectrum(float length, float peak) {
    const float ratio = length / peak;
    return length * std::exp(-0.625f * ratio * ratio);
}

float GetAngularSpeed(float wavenumber) {
    const float ratio = wavenumber / CapillaryWavenumber;
    return std::sqrt(Gravity * wavenumber * (1.0f + ratio * ratio));
}

// A wave's place in the tables: its length, where it is among the waves of its set and which set.
WaterWave MakeWave(const WaterLook& look, float length, float peak, std::uint32_t index, std::uint32_t salt,
                   float amplitude) {
    const float wavenumber = 2.0f * Pi / length;
    // Evenly spread through the set with no two alike, so nothing lines up; the shortest waves go every way.
    const float spreadUnit =
        2.0f * std::fmod(0.31f + 0.618034f * static_cast<float>(index) + 0.17f * Hash01(look.seed, index, salt), 1.0f) -
        1.0f;
    const float shortness = std::clamp(std::log(peak / length) / std::log(60.0f), 0.0f, 1.0f);
    const float spread = Pi * (0.16f + 0.72f * shortness) * std::max(look.directionSpread, 0.0f);
    const float angle = look.windDirection * (Pi / 180.0f) + spread * spreadUnit;
    WaterWave wave;
    wave.direction = {std::cos(angle), std::sin(angle)};
    wave.wavenumber = wavenumber;
    wave.amplitude = amplitude;
    wave.speed = GetAngularSpeed(wavenumber) * look.waveSpeed;
    wave.phase = 2.0f * Pi * Hash01(look.seed, index, salt + 100u);
    // Waves that go to a point come in groups: two bands crossing at about a right angle, each some wavelengths long,
    // so a group is as long along the crest as it is deep, and no two waves have groups alike. The shortest waves have
    // the most varied directions, as the wind's chop does.
    const auto band = [&](std::uint32_t slot, float angleOffset, Vector2& wavenumberVector, float& phase,
                          float& meander) {
        const float bandLength = length * (3.5f + 12.5f * Hash01(look.seed, index, salt + 400u + slot));
        const float bandAngle = 2.0f * Pi * Hash01(look.seed, index, salt + 410u) + angleOffset +
                                (slot == 0 ? 0.0f : (Hash01(look.seed, index, salt + 411u) - 0.5f) * 0.9f);
        const float bandNumber = 2.0f * Pi / bandLength;
        wavenumberVector = {std::cos(bandAngle) * bandNumber, std::sin(bandAngle) * bandNumber};
        phase = 2.0f * Pi * Hash01(look.seed, index, salt + 420u + slot);
        // How far off the way to the point a crest goes where the band bends it: the band's slope, in radians, over its
        // wavenumber, which is the most the crest is moved.
        const float deviation = std::max(look.directionSpread, 0.0f) * (0.18f + 0.30f * shortness) *
                                (0.7f + 0.6f * Hash01(look.seed, index, salt + 430u + slot));
        meander = deviation / bandNumber;
    };
    band(0u, 0.0f, wave.patchA, wave.patchPhaseA, wave.meanderA);
    band(1u, 0.5f * Pi, wave.patchB, wave.patchPhaseB, wave.meanderB);
    return wave;
}

// Where a band of a wave's groups is at a time: the groups travel at the wave's group speed, half of its own, along the
// band's wavenumber vector.
double GetBandPhase(const WaterWave& wave, Vector2 wavenumberVector, float phase, double time) {
    const double groupSpeed = 0.5 * static_cast<double>(wave.speed) / static_cast<double>(wave.wavenumber);
    const double bandNumber =
        std::hypot(static_cast<double>(wavenumberVector.x), static_cast<double>(wavenumberVector.y));
    return static_cast<double>(phase) - bandNumber * groupSpeed * time;
}

// What the groups of a wave that goes to a point do at an offset from it: the gain on its height, how far they move its
// crests from the ellipse, and how fast that changes along X and Z, which tips the way it goes. The shader works the
// same.
struct Groups {
    float gain = 1.0f;
    float wander = 0.0f;
    Vector2 bend;
};

Groups GetGroups(const WaterWave& wave, double dx, double dz, double time) {
    const double bandA = GetBandPhase(wave, wave.patchA, wave.patchPhaseA, time) +
                         static_cast<double>(wave.patchA.x) * dx + static_cast<double>(wave.patchA.y) * dz;
    const double bandB = GetBandPhase(wave, wave.patchB, wave.patchPhaseB, time) +
                         static_cast<double>(wave.patchB.x) * dx + static_cast<double>(wave.patchB.y) * dz;
    const auto sineA = static_cast<float>(std::sin(bandA));
    const auto cosineA = static_cast<float>(std::cos(bandA));
    const auto sineB = static_cast<float>(std::sin(bandB));
    const auto cosineB = static_cast<float>(std::cos(bandB));
    const float high = (0.5f + 0.5f * cosineA) * (0.5f + 0.5f * cosineB);
    Groups groups;
    groups.gain = GroupGain * (GroupFloor + (1.0f - GroupFloor) * Smooth01(0.03f, 0.5f, high));
    groups.wander = wave.meanderA * sineA + wave.meanderB * sineB;
    const float bendA = wave.meanderA * cosineA;
    const float bendB = wave.meanderB * cosineB;
    groups.bend = {bendA * wave.patchA.x + bendB * wave.patchB.x, bendA * wave.patchA.y + bendB * wave.patchB.y};
    return groups;
}

} // namespace

WaterLook WaterLook::Sea() {
    WaterLook look;
    look.absorption = {0.30f, 0.060f, 0.045f, 1.0f};
    look.scatterColor = {0.014f, 0.052f, 0.056f, 1.0f};
    look.murkiness = 0.05f;
    look.waveHeight = 0.7f;
    look.wavelength = 0.0f;
    look.windDirection = 25.0f;
    look.choppiness = 1.0f;
    look.rippleStrength = 1.0f;
    look.foam = 0.45f;
    look.shoreFoam = 0.8f;
    look.refraction = 1.0f;
    look.caustics = 0.7f;
    look.edgeSoftness = 0.3f;
    return look;
}

WaterLook WaterLook::Lake() {
    WaterLook look;
    look.absorption = {0.42f, 0.17f, 0.20f, 1.0f};
    look.scatterColor = {0.020f, 0.036f, 0.026f, 1.0f};
    look.murkiness = 0.28f;
    look.waveHeight = 0.045f;
    look.wavelength = 1.6f;
    look.windDirection = 40.0f;
    look.choppiness = 0.4f;
    look.rippleStrength = 1.0f;
    look.waveSpeed = 1.0f;
    look.foam = 0.0f;
    look.shoreFoam = 0.0f;
    look.refraction = 1.0f;
    look.caustics = 0.35f;
    look.edgeSoftness = 0.12f;
    return look;
}

bool WaterLook::HasSameWaves(const WaterLook& other) const {
    return waveHeight == other.waveHeight && wavelength == other.wavelength && windDirection == other.windDirection &&
           directionSpread == other.directionSpread && waveCenter == other.waveCenter &&
           waveStretch == other.waveStretch && waveConvergence == other.waveConvergence &&
           choppiness == other.choppiness && rippleStrength == other.rippleStrength && waveSpeed == other.waveSpeed &&
           seed == other.seed;
}

void WaterWaves::Configure(const WaterLook& look) {
    if (m_ready && look.HasSameWaves(m_look)) {
        m_look = look;
        return;
    }
    m_look = look;
    m_ready = true;
    const float height = std::max(look.waveHeight, 0.0f);
    const float peak = std::clamp(look.wavelength > 0.0f ? look.wavelength : 40.0f * height, 0.25f, 500.0f);
    m_longest = 2.0f * peak;
    const float shortestLarge = std::max(m_longest / 50.0f, 0.06f);
    const float shortestRipple = std::max(shortestLarge / 55.0f, 0.015f);

    // The larger waves, from the longest to the shortest, whose amplitudes make up the wave height: a sea's significant
    // wave height is four times the standard deviation of its surface.
    const float largeRatio = std::pow(shortestLarge / m_longest, 1.0f / static_cast<float>(LargeCount - 1));
    float variance = 0.0f;
    for (std::uint32_t i = 0; i < LargeCount; ++i) {
        const float length = m_longest * std::pow(largeRatio, static_cast<float>(i));
        m_large[i] = MakeWave(look, length, peak, i, 1u, GetSpectrum(length, peak));
        variance += m_large[i].amplitude * m_large[i].amplitude * 0.5f;
    }
    const float scale = variance > 0.0f ? 0.25f * height / std::sqrt(variance) : 0.0f;
    for (WaterWave& wave : m_large) {
        // Neither too steep to be a wave nor, being gathered, folded over everywhere.
        wave.amplitude = std::min(wave.amplitude * scale, 0.45f / wave.wavenumber);
        const float steepness = std::max(wave.amplitude * wave.wavenumber, 1e-4f);
        wave.choppiness = std::max(look.choppiness, 0.0f) * GatheringPerWave / steepness;
    }

    // The ripples go on from the shortest of those, with the same law, to a centimeter or two, where the water's
    // surface tension and viscosity take them.
    const float rippleRatio = std::pow(shortestRipple / shortestLarge, 1.0f / static_cast<float>(RippleCount));
    for (std::uint32_t i = 0; i < RippleCount; ++i) {
        const float length = shortestLarge * std::pow(rippleRatio, static_cast<float>(i) + 0.5f);
        const float fade = Smooth01(0.012f, 0.05f, length);
        WaterWave wave = MakeWave(look, length, peak, i, 2u,
                                  GetSpectrum(length, peak) * scale * std::max(look.rippleStrength, 0.0f) * fade);
        wave.amplitude = std::min(wave.amplitude, 0.25f / wave.wavenumber);
        m_ripples[i] = wave;
    }
}

WaterWaveSample WaterWaves::Sample(Vector2 position, double time) const {
    const bool converging = m_look.waveConvergence > 0.5f;
    // Where the point is round the center the waves go to, as the shaders work it out: how far in ellipses and which
    // way that grows, and its offset from the center, which the groups' bands are laid over.
    double radius = 1.0;
    double dx = 0.0;
    double dz = 0.0;
    Vector2 gradientRadius;
    if (converging) {
        const double stretch = std::max(static_cast<double>(m_look.waveStretch), 0.1);
        dx = static_cast<double>(position.x) - m_look.waveCenter.x;
        dz = static_cast<double>(position.y) - m_look.waveCenter.y;
        const double ex = dx / stretch;
        radius = std::max(std::sqrt(ex * ex + dz * dz), 1.0);
        gradientRadius = {static_cast<float>(ex / stretch / radius), static_cast<float>(dz / radius)};
    }
    float height = 0.0f;
    Vector2 offset;
    float cx = 0.0f;
    float cz = 0.0f;
    float sxx = 0.0f;
    float sxz = 0.0f;
    float szz = 0.0f;
    for (const WaterWave& wave : m_large) {
        // The way its phase grows, which is the way it goes, and the phase.
        Vector2 along = wave.direction;
        double theta;
        float gain = 1.0f;
        if (converging) {
            // Its groups: where they are the wave is strong, and where they bend its crests it goes off the way to the
            // point.
            const Groups groups = GetGroups(wave, dx, dz, time);
            gain = groups.gain;
            along = {-(gradientRadius.x + groups.bend.x), -(gradientRadius.y + groups.bend.y)};
            theta = -static_cast<double>(wave.wavenumber) * (radius + groups.wander) -
                    static_cast<double>(wave.speed) * time + static_cast<double>(wave.phase);
        } else {
            theta = static_cast<double>(wave.wavenumber) * (static_cast<double>(wave.direction.x) * position.x +
                                                            static_cast<double>(wave.direction.y) * position.y) -
                    static_cast<double>(wave.speed) * time + static_cast<double>(wave.phase);
        }
        const float alongLength = std::max(Length(along), 1e-4f);
        const Vector2 direction = along / alongLength;
        const auto s = static_cast<float>(std::sin(theta));
        const auto c = static_cast<float>(std::cos(theta));
        const float amplitude = wave.amplitude * gain;
        const float ak = amplitude * wave.wavenumber;
        const float qa = wave.choppiness * amplitude;
        height += amplitude * s;
        offset = offset + direction * (qa * c);
        cx += ak * along.x * c;
        cz += ak * along.y * c;
        const float qak = wave.choppiness * ak;
        sxx += qak * direction.x * direction.x * s;
        sxz += qak * direction.x * direction.y * s;
        szz += qak * direction.y * direction.y * s;
    }
    const float gathering = (1.0f - sxx) * (1.0f - szz) - sxz * sxz;
    // Where crests fold the surface has no single slope; the shaders keep it from going to infinity alike.
    const float safe = std::max(gathering, 0.2f);
    WaterWaveSample sample;
    sample.displacement = {offset.x, height, offset.y};
    sample.slope = {(cx * (1.0f - szz) + cz * sxz) / safe, (cz * (1.0f - sxx) + cx * sxz) / safe};
    sample.gathering = gathering;
    return sample;
}

float WaterWaves::GetGain(std::uint32_t wave, Vector2 position, double time) const {
    if (m_look.waveConvergence <= 0.5f || wave >= LargeCount) {
        return 1.0f;
    }
    return GetGroups(m_large[wave], static_cast<double>(position.x) - m_look.waveCenter.x,
                     static_cast<double>(position.y) - m_look.waveCenter.y, time)
        .gain;
}

float WaterWaves::GetHeight(Vector2 position, double time) const {
    // The point that the waves carry to this one is found by walking back from it; the displacement changes slowly
    // enough over the distance for a few steps to settle.
    Vector2 rest = position;
    for (int step = 0; step < 4; ++step) {
        const Vector3 displacement = Sample(rest, time).displacement;
        rest = {position.x - displacement.x, position.y - displacement.z};
    }
    return Sample(rest, time).displacement.y;
}

Vector2 WaterWaves::GetSlope(Vector2 position, double time) const {
    Vector2 rest = position;
    for (int step = 0; step < 4; ++step) {
        const Vector3 displacement = Sample(rest, time).displacement;
        rest = {position.x - displacement.x, position.y - displacement.z};
    }
    Vector2 slope = Sample(rest, time).slope;
    for (const WaterWave& wave : m_ripples) {
        const double theta =
            static_cast<double>(wave.wavenumber) * (static_cast<double>(wave.direction.x) * position.x +
                                                    static_cast<double>(wave.direction.y) * position.y) -
            static_cast<double>(wave.speed) * time + static_cast<double>(wave.phase);
        const float slopeHere = wave.amplitude * wave.wavenumber * static_cast<float>(std::cos(theta));
        slope = slope + wave.direction * slopeHere;
    }
    return slope;
}

void WaterWaves::GetPhases(Vector2 origin, double time, std::array<float, LargeCount>& large,
                           std::array<float, RippleCount>& ripples, std::array<Vector2, LargeCount>* patches) const {
    const auto wrap = [](double theta) {
        double wrapped = std::fmod(theta, TwoPi);
        if (wrapped < 0.0) {
            wrapped += TwoPi;
        }
        return static_cast<float>(wrapped);
    };
    const auto phaseOf = [&](const WaterWave& wave) {
        return wrap(static_cast<double>(wave.wavenumber) * (static_cast<double>(wave.direction.x) * origin.x +
                                                            static_cast<double>(wave.direction.y) * origin.y) -
                    static_cast<double>(wave.speed) * time + static_cast<double>(wave.phase));
    };
    const bool converging = m_look.waveConvergence > 0.5f;
    for (std::uint32_t i = 0; i < LargeCount; ++i) {
        // Waves that go to a point have their phase from how far they are from it, which the shader works out.
        large[i] = converging
                       ? wrap(static_cast<double>(m_large[i].phase) - static_cast<double>(m_large[i].speed) * time)
                       : phaseOf(m_large[i]);
    }
    for (std::uint32_t i = 0; i < RippleCount; ++i) {
        ripples[i] = phaseOf(m_ripples[i]);
    }
    if (patches) {
        for (std::uint32_t i = 0; i < LargeCount; ++i) {
            const WaterWave& wave = m_large[i];
            (*patches)[i] = {wrap(GetBandPhase(wave, wave.patchA, wave.patchPhaseA, time)),
                             wrap(GetBandPhase(wave, wave.patchB, wave.patchPhaseB, time))};
        }
    }
}

} // namespace Spot
