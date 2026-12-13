#include <spot.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

using Catch::Approx;

namespace {

// What the shaders read as a half float, back to a float.
float FromHalf(std::uint16_t half) {
    const int sign = (half >> 15) & 1;
    const int exponent = (half >> 10) & 0x1f;
    const int mantissa = half & 0x3ff;
    float value;
    if (exponent == 0) {
        value = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 31) {
        value = INFINITY;
    } else {
        value = std::ldexp(static_cast<float>(mantissa + 1024), exponent - 25);
    }
    return sign ? -value : value;
}

// The root mean square of the surface's height over a patch of the water, at a time.
float GetRootMeanSquare(const Spot::WaterWaves& waves, double time) {
    double sum = 0.0;
    int count = 0;
    for (int z = 0; z < 40; ++z) {
        for (int x = 0; x < 40; ++x) {
            const float height =
                waves.GetHeight({static_cast<float>(x) * 7.3f - 140.0f, static_cast<float>(z) * 6.1f + 20.0f}, time);
            sum += static_cast<double>(height) * height;
            ++count;
        }
    }
    return static_cast<float>(std::sqrt(sum / count));
}

} // namespace

TEST_CASE("Waves make a sea whose height is the look's, and that the same seed makes again", "[water]") {
    Spot::WaterLook look = Spot::WaterLook::Sea();
    look.waveHeight = 1.0f;
    const Spot::WaterWaves waves(look);
    // The significant wave height is four times the standard deviation of the surface, here seen over a patch of sea at
    // some moment, whose waves are many enough for it to hold about.
    const float deviation = GetRootMeanSquare(waves, 12.5);
    INFO("Deviation " << deviation);
    CHECK(deviation * 4.0f == Approx(1.0f).epsilon(0.45));

    const Spot::WaterWaves again(look);
    CHECK(waves.GetHeight({10.0f, -4.0f}, 3.0) == again.GetHeight({10.0f, -4.0f}, 3.0));
    look.seed = 7;
    const Spot::WaterWaves other(look);
    CHECK(waves.GetHeight({10.0f, -4.0f}, 3.0) != other.GetHeight({10.0f, -4.0f}, 3.0));

    // Calm water is flat, and the waves move with time.
    look.waveHeight = 0.0f;
    const Spot::WaterWaves calm(look);
    CHECK(calm.GetHeight({3.0f, 4.0f}, 1.0) == 0.0f);
    CHECK(waves.GetHeight({10.0f, -4.0f}, 3.0) != waves.GetHeight({10.0f, -4.0f}, 4.0));
}

TEST_CASE("Waves are Gerstner's: the height asked for at a point is that of the point the waves carry there",
          "[water]") {
    const Spot::WaterWaves waves(Spot::WaterLook::Sea());
    for (const Spot::Vector2 at :
         {Spot::Vector2{0.0f, 0.0f}, Spot::Vector2{37.0f, -12.0f}, Spot::Vector2{-80.0f, 55.0f}}) {
        const float height = waves.GetHeight(at, 6.0);
        // The point that lands there is found by walking back; its displacement puts it where it was asked.
        Spot::Vector2 rest = at;
        for (int step = 0; step < 8; ++step) {
            const Spot::Vector3 displacement = waves.Sample(rest, 6.0).displacement;
            rest = {at.x - displacement.x, at.y - displacement.z};
        }
        const Spot::Vector3 displacement = waves.Sample(rest, 6.0).displacement;
        CHECK(rest.x + displacement.x == Approx(at.x).margin(0.002f));
        CHECK(rest.y + displacement.z == Approx(at.y).margin(0.002f));
        CHECK(displacement.y == Approx(height).margin(0.002f));
    }
    // Crests gather: where the surface folds, the shaders' foam starts.
    float lowest = 1.0f;
    for (int i = 0; i < 4000; ++i) {
        const Spot::Vector2 at{static_cast<float>(i % 80) * 3.7f, static_cast<float>(i / 80) * 4.1f};
        lowest = std::min(lowest, waves.Sample(at, 2.0).gathering);
    }
    CHECK(lowest < 0.7f);
    CHECK(lowest > -1.0f);
}

TEST_CASE("The slope of the waves is the slope of their height", "[water]") {
    Spot::WaterLook look = Spot::WaterLook::Lake();
    const Spot::WaterWaves waves(look);
    const Spot::Vector2 at{4.0f, 9.0f};
    const float step = 0.02f;
    const float alongX =
        (waves.GetHeight({at.x + step, at.y}, 2.0) - waves.GetHeight({at.x - step, at.y}, 2.0)) / (2.0f * step);
    const float alongZ =
        (waves.GetHeight({at.x, at.y + step}, 2.0) - waves.GetHeight({at.x, at.y - step}, 2.0)) / (2.0f * step);
    const Spot::Vector2 slope = waves.GetSlope(at, 2.0);
    // The slope has the ripples too, smaller than the larger waves a lake has, so the two are near, not equal.
    CHECK(slope.x == Approx(alongX).margin(0.06f));
    CHECK(slope.y == Approx(alongZ).margin(0.06f));
}

TEST_CASE("The phases handed to shaders are the waves' own, relative to an origin", "[water]") {
    const Spot::WaterWaves waves(Spot::WaterLook::Sea());
    const Spot::Vector2 origin{1280.0f, -640.0f};
    std::array<float, Spot::WaterWaves::LargeCount> large;
    std::array<float, Spot::WaterWaves::RippleCount> ripples;
    const double time = 91234.5;
    waves.GetPhases(origin, time, large, ripples);
    // What a shader works out: the wavenumber along the wave of the point relative to the origin, plus the phase.
    const Spot::Vector2 at{1301.0f, -622.0f};
    const Spot::Vector2 relative = at - origin;
    const auto wrapped = [](double angle) {
        const double wrap = std::fmod(angle, 2.0 * std::numbers::pi);
        return wrap < 0.0 ? wrap + 2.0 * std::numbers::pi : wrap;
    };
    for (std::uint32_t i = 0; i < Spot::WaterWaves::LargeCount; ++i) {
        const Spot::WaterWave& wave = waves.GetLarge()[i];
        const double shader =
            wave.wavenumber * (wave.direction.x * relative.x + wave.direction.y * relative.y) + large[i];
        const double cpu =
            wave.wavenumber * (wave.direction.x * at.x + wave.direction.y * at.y) - wave.speed * time + wave.phase;
        CHECK(std::sin(shader) == Approx(std::sin(cpu)).margin(0.01));
    }
}

namespace {

// A sea round an island: the waves go to its center, along ellipses wider along X than Z.
Spot::WaterLook GetIslandSea() {
    Spot::WaterLook look = Spot::WaterLook::Sea();
    look.waveHeight = 1.0f;
    look.waveCenter = {40.0f, -25.0f};
    look.waveStretch = 1.4f;
    look.waveConvergence = 1.0f;
    return look;
}

} // namespace

TEST_CASE("Waves that go to a point head for it, in groups, and keep the wave height", "[water]") {
    const Spot::WaterLook look = GetIslandSea();
    const Spot::WaterWaves waves(look);
    double sum = 0.0;
    double alongRadius = 0.0;
    double alongCrest = 0.0;
    int count = 0;
    for (int ring = 0; ring < 20; ++ring) {
        for (int step = 0; step < 90; ++step) {
            const double angle = (static_cast<double>(step) + 0.37 * ring) * 2.0 * std::numbers::pi / 90.0;
            const double radius = 700.0 + 45.0 * ring;
            const double cosine = std::cos(angle);
            const double sine = std::sin(angle);
            const Spot::Vector2 at{look.waveCenter.x + static_cast<float>(look.waveStretch * radius * cosine),
                                   look.waveCenter.y + static_cast<float>(radius * sine)};
            // The way the distance in ellipses grows there, and along the ellipse.
            const Spot::Vector2 outward =
                Spot::Normalize(Spot::Vector2{static_cast<float>(cosine / look.waveStretch), static_cast<float>(sine)});
            const Spot::Vector2 around{-outward.y, outward.x};
            const float height = waves.Sample(at, 3.0).displacement.y;
            sum += static_cast<double>(height) * height;
            alongRadius += std::abs(waves.Sample(at + outward * 5.0f, 3.0).displacement.y - height);
            alongCrest += std::abs(waves.Sample(at + around * 5.0f, 3.0).displacement.y - height);
            ++count;
        }
    }
    const double deviation = std::sqrt(sum / count);
    INFO("Deviation " << deviation << ", along the radius " << alongRadius << ", along the crests " << alongCrest);
    CHECK(deviation * 4.0 == Approx(1.0).epsilon(0.5));
    // Crests run along the coast: the surface changes far more going toward the point than along the ellipse.
    CHECK(alongRadius > 1.3 * alongCrest);
}

TEST_CASE("The groups of waves that go to a point differ from wave to wave and are not everywhere", "[water]") {
    const Spot::WaterLook look = GetIslandSea();
    const Spot::WaterWaves waves(look);
    // A wave's groups raise it in places and lower it in others, keeping its energy, and no two waves have them alike.
    double sum = 0.0;
    float lowest = 1e9f;
    float highest = 0.0f;
    int weak = 0;
    int strong = 0;
    int count = 0;
    for (int z = 0; z < 100; ++z) {
        for (int x = 0; x < 100; ++x) {
            const Spot::Vector2 at{look.waveCenter.x + 700.0f + static_cast<float>(x) * 19.0f,
                                   look.waveCenter.y - 950.0f + static_cast<float>(z) * 19.0f};
            const float gain = waves.GetGain(10, at, 4.0);
            sum += static_cast<double>(gain) * gain;
            lowest = std::min(lowest, gain);
            highest = std::max(highest, gain);
            weak += gain < 0.7f ? 1 : 0;
            strong += gain > 1.3f ? 1 : 0;
            ++count;
        }
    }
    INFO("Lowest " << lowest << ", highest " << highest << ", weak " << weak << ", strong " << strong);
    CHECK(lowest >= 0.47f);
    CHECK(highest <= 1.5801f);
    CHECK(weak > count / 10);
    CHECK(strong > count / 20);
    CHECK(std::sqrt(sum / count) == Approx(1.0).epsilon(0.25));

    const Spot::Vector2 at{900.0f, 100.0f};
    CHECK(waves.GetGain(10, at, 4.0) != waves.GetGain(11, at, 4.0));
    // They move with time, and the waves that go one way do not have them.
    CHECK(waves.GetGain(10, at, 4.0) != waves.GetGain(10, at, 40.0));
    Spot::WaterLook plane = look;
    plane.waveConvergence = 0.0f;
    CHECK(Spot::WaterWaves(plane).GetGain(10, at, 4.0) == 1.0f);
    CHECK(waves.GetLarge()[1].patchA.x != waves.GetLarge()[2].patchA.x);
    CHECK(waves.GetLarge()[1].patchPhaseA != waves.GetLarge()[2].patchPhaseA);
}

TEST_CASE("The group phases handed to shaders are the groups' own, relative to the point the waves go to", "[water]") {
    const Spot::WaterLook look = GetIslandSea();
    const Spot::WaterWaves waves(look);
    std::array<float, Spot::WaterWaves::LargeCount> large;
    std::array<float, Spot::WaterWaves::RippleCount> ripples;
    std::array<Spot::Vector2, Spot::WaterWaves::LargeCount> groups;
    const double time = 91234.5;
    waves.GetPhases({1280.0f, -640.0f}, time, large, ripples, &groups);
    const Spot::Vector2 offset{310.0f, -205.0f};
    for (std::uint32_t i = 0; i < Spot::WaterWaves::LargeCount; ++i) {
        const Spot::WaterWave& wave = waves.GetLarge()[i];
        // The groups go at the group speed, half the wave's own, along each band's wavenumber vector.
        const double groupSpeed = 0.5 * wave.speed / wave.wavenumber;
        const double bandA = std::hypot(wave.patchA.x, wave.patchA.y);
        const double bandB = std::hypot(wave.patchB.x, wave.patchB.y);
        const double shaderA = wave.patchA.x * offset.x + wave.patchA.y * offset.y + groups[i].x;
        const double cpuA =
            wave.patchA.x * offset.x + wave.patchA.y * offset.y + wave.patchPhaseA - bandA * groupSpeed * time;
        const double shaderB = wave.patchB.x * offset.x + wave.patchB.y * offset.y + groups[i].y;
        const double cpuB =
            wave.patchB.x * offset.x + wave.patchB.y * offset.y + wave.patchPhaseB - bandB * groupSpeed * time;
        CHECK(std::sin(shaderA) == Approx(std::sin(cpuA)).margin(0.01));
        CHECK(std::sin(shaderB) == Approx(std::sin(cpuB)).margin(0.01));
    }
}

TEST_CASE("Ripples spread from a disturbance as rings that fade, and the water goes calm", "[water]") {
    Spot::WaterRipples ripples({.resolution = 128, .cellSize = 0.1f});
    CHECK_FALSE(ripples.IsActive());
    CHECK_FALSE(ripples.TakeChanged());
    ripples.Disturb({0.05f, 0.05f}, 0.2f, -0.03f);
    CHECK(ripples.IsActive());
    CHECK(ripples.GetHeight({0.05f, 0.05f}) < -0.01f);
    // The dip fills and a ring leaves it, a crest that is taller than the water was left and goes outward: half a
    // second on, about where waves of its speed have got to.
    for (int i = 0; i < 30; ++i) {
        ripples.Step(1.0f / 60.0f);
    }
    float crest = 0.0f;
    float farthest = 0.0f;
    for (int x = 2; x < 60; ++x) {
        const float height = ripples.GetHeight({0.05f + static_cast<float>(x) * 0.1f, 0.05f});
        if (height > crest) {
            crest = height;
            farthest = static_cast<float>(x) * 0.1f;
        }
    }
    INFO("Crest " << crest << " meters at " << farthest << " m");
    CHECK(crest > 0.0003f);
    CHECK(farthest > 0.4f);
    CHECK(farthest < 1.6f);
    CHECK(ripples.TakeChanged());
    CHECK_FALSE(ripples.TakeChanged());
    // The ripples fade; in the end nothing moves and nothing is sent to the GPU.
    for (int i = 0; i < 60 * 12 && ripples.IsActive(); ++i) {
        ripples.Step(1.0f / 60.0f);
    }
    CHECK_FALSE(ripples.IsActive());
    CHECK(ripples.GetHeight({0.05f, 0.05f}) == 0.0f);
    ripples.TakeChanged();
    ripples.Step(1.0f / 60.0f);
    CHECK_FALSE(ripples.TakeChanged());
}

TEST_CASE("Ripples stay steady at any frame length, however hard they are stirred", "[water]") {
    for (const float frame : {1.0f / 240.0f, 1.0f / 60.0f, 1.0f / 15.0f, 0.25f}) {
        Spot::WaterRipples ripples({.resolution = 64, .cellSize = 0.05f, .waveSpeed = 3.0f});
        ripples.Disturb({0.0f, 0.0f}, 0.15f, -0.5f);
        ripples.Disturb({0.3f, 0.1f}, 0.1f, 0.4f);
        float largest = 0.0f;
        for (int i = 0; i < 400; ++i) {
            ripples.Step(frame);
            largest = std::max(largest, std::abs(ripples.GetHeight({0.1f, 0.05f})));
        }
        INFO("Frame " << frame << ", largest " << largest);
        CHECK(std::isfinite(largest));
        CHECK(largest < 0.6f);
    }
    // Time passes at the same speed whatever the frames, so a ring is as far from where it began.
    const auto reach = [](float frame) {
        Spot::WaterRipples ripples({.resolution = 128, .cellSize = 0.1f});
        ripples.Disturb({0.05f, 0.05f}, 0.25f, -0.05f);
        for (float time = 0.0f; time < 0.6f; time += frame) {
            ripples.Step(frame);
        }
        float farthest = 0.0f;
        float strongest = 0.0f;
        for (int x = 3; x < 60; ++x) {
            const float height = std::abs(ripples.GetHeight({0.05f + static_cast<float>(x) * 0.1f, 0.05f}));
            if (height > strongest) {
                strongest = height;
                farthest = static_cast<float>(x) * 0.1f;
            }
        }
        return farthest;
    };
    CHECK(reach(1.0f / 120.0f) == Approx(reach(1.0f / 30.0f)).margin(0.4f));
}

TEST_CASE("Ripples follow a point and keep what is in the world where it is", "[water]") {
    Spot::WaterRipples ripples({.resolution = 128, .cellSize = 0.1f});
    ripples.Disturb({0.45f, 0.05f}, 0.2f, -0.04f);
    const float before = ripples.GetHeight({0.45f, 0.05f});
    CHECK(before < -0.01f);
    // The square moves along with whole cells; the dip is where it was in the world.
    ripples.Recenter({3.0f, 0.0f});
    CHECK(ripples.GetCenter().x == Approx(3.0f).margin(0.1f));
    CHECK(ripples.GetHeight({0.45f, 0.05f}) == before);
    // Past the square's far edge, nothing: it was lost, and what comes into the square on the other side is calm.
    ripples.Recenter({60.0f, 0.0f});
    CHECK(ripples.GetHeight({0.45f, 0.05f}) == 0.0f);
    ripples.Recenter({0.45f, 0.05f});
    CHECK(ripples.GetHeight({0.45f, 0.05f}) == 0.0f);
    // A disturbance outside the square is ignored.
    ripples.Disturb({500.0f, 0.0f}, 0.2f, -0.1f);
    ripples.Step(1.0f / 60.0f);
    CHECK_FALSE(ripples.IsActive());
}

TEST_CASE("Ripples pack their height, foam and slope as the half floats of a texture", "[water]") {
    Spot::WaterRipples ripples({.resolution = 64, .cellSize = 0.1f});
    ripples.Disturb({0.35f, 0.35f}, 0.3f, -0.04f);
    ripples.AddFoam({0.35f, 0.35f}, 0.3f, 0.8f);
    ripples.Step(1.0f / 60.0f);
    REQUIRE(ripples.GetPixels().size() == 64u * 64u * 4u);
    // The cell holding the point, in the world's cells wrapped into the square.
    const std::uint32_t x = 3;
    const std::uint32_t z = 3;
    const auto* pixel = &ripples.GetPixels()[(z * 64 + x) * 4];
    INFO("Height " << FromHalf(pixel[0]) << ", foam " << FromHalf(pixel[1]));
    CHECK(FromHalf(pixel[0]) == Approx(ripples.GetHeight({0.35f, 0.35f})).margin(0.001f));
    CHECK(FromHalf(pixel[0]) < -0.01f);
    CHECK(FromHalf(pixel[1]) > 0.4f);
    // Left of the dip's middle the water slopes up toward it from below, so its slope along X is negative to the left
    // and positive to the right: the water rises away from its low middle.
    const auto* left = &ripples.GetPixels()[(z * 64 + (x - 2)) * 4];
    const auto* right = &ripples.GetPixels()[(z * 64 + (x + 2)) * 4];
    CHECK(FromHalf(left[2]) < 0.0f);
    CHECK(FromHalf(right[2]) > 0.0f);
    // Foam fades.
    float foam = FromHalf(pixel[1]);
    for (int i = 0; i < 60 * 8; ++i) {
        ripples.Step(1.0f / 60.0f);
    }
    foam = ripples.GetFoam({0.35f, 0.35f});
    CHECK(foam < 0.2f);
}

TEST_CASE("Water bodies take the rectangle their entity's transform makes, and answer what is over them",
          "[water][scene]") {
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Pond");
    entity.GetTransform().SetPosition({10.0f, 2.0f, -4.0f});
    entity.GetTransform().SetScale({24.0f, 1.0f, 12.0f});
    auto& water = entity.AddComponent<Spot::WaterBody>();
    water.look.waveHeight = 0.0f;
    CHECK(water.Covers({10.0f, 0.0f, -4.0f}));
    CHECK(water.Covers({21.0f, 5.0f, 1.0f}));
    CHECK_FALSE(water.Covers({23.0f, 0.0f, -4.0f}));
    CHECK_FALSE(water.Covers({10.0f, 0.0f, 3.0f}));
    // With no waves it is flat at the entity's height, and what is under it is that deep.
    CHECK(water.GetHeight({10.0f, 0.0f, -4.0f}) == Approx(2.0f).margin(1e-4f));
    CHECK(water.GetDepthAt({10.0f, 0.5f, -4.0f}) == Approx(1.5f).margin(1e-4f));
    CHECK(water.GetNormal({10.0f, 0.0f, -4.0f}).y > 0.99f);
    // Turned a quarter around, its long side lies along Z.
    entity.GetTransform().SetRotation(
        Spot::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::numbers::pi_v<float> * 0.5f));
    CHECK(water.Covers({10.0f, 0.0f, 6.0f}));
    CHECK_FALSE(water.Covers({21.0f, 0.0f, -4.0f}));
    auto* surface = water.GetSurface();
    REQUIRE(surface != nullptr);
    CHECK(surface->GetDesc().size.x == Approx(24.0f));
    CHECK(surface->GetDesc().size.y == Approx(12.0f));
    CHECK(surface->Covers({10.0f, 6.0f}));
}

TEST_CASE("Water bodies are stirred by what falls in, wades or shoots it", "[water][scene]") {
    Spot::Scene scene;
    auto& camera = scene.CreateEntity("Camera");
    camera.AddComponent<Spot::Camera>();
    auto& entity = scene.CreateEntity("Lake");
    entity.GetTransform().SetScale({60.0f, 1.0f, 60.0f});
    auto& water = entity.AddComponent<Spot::WaterBody>();
    water.look.waveHeight = 0.0f;
    scene.Update(1.0f / 60.0f);
    REQUIRE(water.GetNearRipples() != nullptr);
    // Splashes sink the water where they land, and ripples leave it as the water settles.
    water.Splash({1.0f, 0.0f, 0.5f}, 1.0f);
    CHECK(water.GetHeight({1.0f, 0.0f, 0.5f}) < -0.01f);
    CHECK(water.GetFoam({1.0f, 0.0f, 0.5f}) > 0.2f);
    float lowest = 0.0f;
    for (int i = 0; i < 90; ++i) {
        scene.Update(1.0f / 60.0f);
        for (int x = 0; x < 30; ++x) {
            lowest = std::min(lowest, water.GetHeight({1.0f + static_cast<float>(x) * 0.1f, 0.0f, 0.5f}));
        }
    }
    CHECK(lowest < 0.0f);
    // A body wading drags its wake behind it.
    water.Wake({-5.0f, 0.0f, -5.0f}, {-4.0f, 0.0f, -5.0f}, 0.2f, -0.03f);
    CHECK(water.GetHeight({-4.0f, 0.0f, -5.0f}) < -0.005f);
    // Away from the water, nothing happens, and a water that does not stir ignores it all.
    water.Splash({200.0f, 0.0f, 0.0f}, 1.0f);
    water.stirring = false;
    CHECK(water.GetHeight({-4.0f, 0.0f, -5.0f}) == Approx(0.0f).margin(1e-4f));
}

TEST_CASE("Water bodies save and load their look", "[water][scene]") {
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Sea");
    auto& water = entity.AddComponent<Spot::WaterBody>();
    water.look = Spot::WaterLook::Sea();
    water.look.seed = 9;
    water.cellSize = 0.75f;
    water.stirringStrength = 2.0f;
    Spot::Scene copy;
    REQUIRE(copy.LoadFromString(scene.SaveToString()));
    const auto* loaded = copy.FindComponent<Spot::WaterBody>();
    REQUIRE(loaded != nullptr);
    CHECK(loaded->look == water.look);
    CHECK(loaded->cellSize == 0.75f);
    CHECK(loaded->stirringStrength == 2.0f);
}
