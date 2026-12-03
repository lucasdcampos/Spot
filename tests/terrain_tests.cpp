#include "registered_assets.h"
#include "temp_directory.h"
#include <spot.h>
#include <spot/scene/physics/physics_world.h>
#include <spot_import.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <vector>

using Catch::Approx;

namespace {

// Little-endian 16-bit samples, row after row, as .r16 files hold them.
std::vector<std::byte> ToR16(const std::vector<std::uint16_t>& samples) {
    std::vector<std::byte> bytes;
    for (const std::uint16_t sample : samples) {
        bytes.push_back(static_cast<std::byte>(sample & 0xff));
        bytes.push_back(static_cast<std::byte>(sample >> 8));
    }
    return bytes;
}

} // namespace

TEST_CASE("Heightmaps read square .r16 grids and sample them as their triangles", "[terrain][assets]") {
    // A 3 by 3 grid rising along X: 0, half and full height in each row.
    const auto heightmap = Spot::Heightmap::FromR16(ToR16({0, 32768, 65535, 0, 32768, 65535, 0, 32768, 65535}));
    REQUIRE(heightmap);
    CHECK(heightmap->columns == 3);
    CHECK(heightmap->rows == 3);
    CHECK(heightmap->GetSample(2, 0) == Approx(1.0f));
    CHECK(heightmap->GetSample(-5, 9) == Approx(0.0f));
    CHECK(heightmap->Sample({0.25f, 0.5f}) == Approx(0.25f).margin(0.001f));
    CHECK(heightmap->Sample({1.0f, 1.0f}) == Approx(1.0f));
    // A slope of the full height over half the width tilts the normal back along -X.
    const Spot::Vector3 normal = heightmap->SampleNormal({0.5f, 0.5f}, {2.0f, 2.0f}, 1.0f);
    CHECK(normal.x < -0.4f);
    CHECK(std::abs(normal.z) < 0.001f);
    CHECK(Spot::Length(normal) == Approx(1.0f));

    // Each cell is split from its first corner to the opposite one, as physics splits it.
    const auto saddle = Spot::Heightmap::FromR16(ToR16({0, 0, 0, 65535}));
    REQUIRE(saddle);
    CHECK(saddle->Sample({0.75f, 0.25f}) == Approx(0.25f).margin(0.001f));
    CHECK(saddle->Sample({0.25f, 0.75f}) == Approx(0.25f).margin(0.001f));

    CHECK_FALSE(Spot::Heightmap::FromR16(ToR16({1, 2, 3})));
    CHECK_FALSE(Spot::Heightmap::FromR16(ToR16({7})));
    CHECK_FALSE(Spot::Heightmap::FromR16(std::vector<std::byte>(5)));
}

TEST_CASE("Heightmap assets are imported from .r16 files and loaded with or without graphics", "[terrain][assets]") {
    const TempDirectory project;
    const auto sources = project.GetPath() / "assets";
    std::filesystem::create_directories(sources);
    std::vector<std::uint16_t> samples(17 * 17);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<std::uint16_t>(i * 200);
    }
    {
        const auto bytes = ToR16(samples);
        std::ofstream file(sources / "hills.r16", std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    Spot::AssetDatabase database(sources, project.GetPath() / "imported");
    CHECK(database.Refresh() == 1);
    const auto id = database.FindByPath("hills.r16");
    REQUIRE(id);
    const Spot::AssetInfo* info = database.Find(*id);
    REQUIRE(info);
    CHECK(info->type == Spot::AssetType::Heightmap);

    Spot::Tests::RegisteredAssetManager assets(project.GetPath() / "imported");
    const auto heightmap = assets.Load<Spot::Heightmap>(info->id);
    REQUIRE(heightmap);
    CHECK(heightmap->columns == 17);
    CHECK(heightmap->samples == samples);
}

namespace {

// 33 by 33 samples rising along X from 0 to full height, with a bump in the middle.
Spot::AssetRef<Spot::Heightmap> MakeSlope() {
    Spot::Heightmap heightmap{.columns = 33, .rows = 33, .samples = std::vector<std::uint16_t>(33 * 33)};
    for (std::uint32_t z = 0; z < 33; ++z) {
        for (std::uint32_t x = 0; x < 33; ++x) {
            const float bump =
                std::max(0.0f, 1.0f - std::hypot(static_cast<float>(x) - 16.0f, static_cast<float>(z) - 16.0f) / 6.0f);
            const float height = std::min(static_cast<float>(x) / 32.0f * 0.5f + bump * 0.5f, 1.0f);
            heightmap.samples[z * 33 + x] = static_cast<std::uint16_t>(std::lround(height * 65535.0f));
        }
    }
    return Spot::AssetRef<Spot::Heightmap>({}, std::make_shared<const Spot::Heightmap>(std::move(heightmap)));
}

} // namespace

TEST_CASE("Terrains place their heightmap from their entity and answer its height and normal", "[terrain][scene]") {
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Ground");
    entity.GetTransform().SetPosition({-32.0f, 2.0f, -32.0f});
    auto& terrain = entity.AddComponent<Spot::Terrain>();
    terrain.heightmap = MakeSlope();
    terrain.size = {64.0f, 10.0f, 64.0f};
    // At the first corner, the far edge along X, and between samples, as the heightmap interpolates it.
    CHECK(terrain.GetHeight({-32.0f, 0.0f, -32.0f}) == Approx(2.0f).margin(0.01f));
    CHECK(terrain.GetHeight({32.0f, 0.0f, -32.0f}) == Approx(7.0f).margin(0.01f));
    CHECK(terrain.GetHeight({-16.0f, 0.0f, -30.0f}) == Approx(2.0f + 1.25f).margin(0.01f));
    CHECK(terrain.Contains({0.0f, 0.0f, 0.0f}));
    CHECK_FALSE(terrain.Contains({40.0f, 0.0f, 0.0f}));
    // Rising along X, the ground faces back along -X.
    CHECK(terrain.GetNormal({-20.0f, 0.0f, -30.0f}).x < -0.01f);
    CHECK(terrain.GetSurface() != nullptr);
    CHECK(terrain.GetSurface()->GetHeight({-16.0f, -30.0f}) == Approx(terrain.GetHeight({-16.0f, 0.0f, -30.0f})));
}

TEST_CASE("Terrains say which layer of their look covers the ground at a point", "[terrain][scene]") {
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Ground");
    entity.GetTransform().SetPosition({-32.0f, 2.0f, -32.0f});
    auto& terrain = entity.AddComponent<Spot::Terrain>();
    terrain.heightmap = MakeSlope();
    terrain.size = {64.0f, 10.0f, 64.0f};
    terrain.look.slopeStart = 10.0f;
    terrain.look.slopeEnd = 15.0f;
    terrain.look.lowHeight = 3.0f;
    terrain.look.lowBlend = 0.5f;
    // The bump's flank is steep, the first corner low and gentle, and the far side high and gentle.
    CHECK(terrain.GetLayer({-6.0f, 0.0f, 0.0f}) == 1);
    CHECK(terrain.GetLayer({-30.0f, 0.0f, -30.0f}) == 2);
    CHECK(terrain.GetLayer({20.0f, 0.0f, 20.0f}) == 0);
    // Steep ground stays the second layer however low it is.
    terrain.look.lowHeight = 100.0f;
    CHECK(terrain.GetLayer({-6.0f, 0.0f, 0.0f}) == 1);
    CHECK(terrain.GetLayer({20.0f, 0.0f, 20.0f}) == 2);
}

TEST_CASE("Gradient and fractal noise are smooth, repeatable and within their ranges", "[terrain][math]") {
    float low = 1.0f;
    float high = 0.0f;
    float largestStep = 0.0f;
    for (int i = 0; i < 2000; ++i) {
        const float x = static_cast<float>(i) * 0.037f - 20.0f;
        const float y = static_cast<float>(i % 97) * 0.21f;
        const float value = Spot::GetFractalNoise(x, y, 3, 7);
        low = std::min(low, value);
        high = std::max(high, value);
        CHECK(value == Spot::GetFractalNoise(x, y, 3, 7));
        const float gradient = Spot::GetGradientNoise(x, y, 7);
        CHECK(std::abs(gradient) < 1.0f);
        largestStep = std::max(largestStep, std::abs(Spot::GetGradientNoise(x + 0.01f, y, 7) - gradient));
    }
    CHECK(low >= 0.0f);
    CHECK(high <= 1.0f);
    // It spans much of its range, and moves little between near points.
    CHECK(high - low > 0.5f);
    CHECK(largestStep < 0.05f);
    CHECK(Spot::GetGradientNoise(3.3f, 1.7f, 1) != Spot::GetGradientNoise(3.3f, 1.7f, 2));

    // Thresholded by its quantiles, patches cover as much of the ground as asked, though the noise is mostly middling.
    for (const float coverage : {0.1f, 0.3f, 0.6f}) {
        float covered = 0.0f;
        constexpr int Side = 120;
        for (int z = 0; z < Side; ++z) {
            for (int x = 0; x < Side; ++x) {
                const float noise =
                    Spot::GetFractalNoise(static_cast<float>(x) * 0.37f, static_cast<float>(z) * 0.41f, 3, 5);
                covered += Spot::GetNoiseCover(noise, 3, coverage);
            }
        }
        CAPTURE(coverage);
        CHECK(covered / (Side * Side) == Approx(coverage).margin(0.07f));
    }
    CHECK(Spot::GetNoiseCover(0.9f, 2, 0.0f) == 0.0f);
    CHECK(Spot::GetNoiseCover(0.1f, 2, 1.0f) == 1.0f);
    CHECK(Spot::GetFractalNoiseQuantile(2, 0.2f) < Spot::GetFractalNoiseQuantile(2, 0.8f));
}

TEST_CASE("Terrains have dry and bare patches on their first layer, as much as their look asks", "[terrain][scene]") {
    Spot::TerrainVariation variation;
    // None by default, anywhere.
    CHECK(variation.Sample({12.0f, -40.0f}) == Spot::Vector2{});
    variation.patchSize = 20.0f;
    variation.dryness = 0.4f;
    variation.bareness = 0.3f;
    const auto shares = [](const Spot::TerrainVariation& look) {
        Spot::Vector2 total{};
        Spot::Vector2 extremes{1.0f, 0.0f};
        constexpr int Side = 80;
        for (int z = 0; z < Side; ++z) {
            for (int x = 0; x < Side; ++x) {
                const Spot::Vector2 at = look.Sample({static_cast<float>(x) * 4.0f, static_cast<float>(z) * 4.0f});
                CHECK(at.x >= 0.0f);
                CHECK(at.x <= 1.0f);
                CHECK(at.y >= 0.0f);
                CHECK(at.y <= 1.0f);
                total += at;
                extremes = {std::min(extremes.x, at.y), std::max(extremes.y, at.y)};
            }
        }
        return std::pair{total / static_cast<float>(Side * Side), extremes};
    };
    const auto [some, someExtremes] = shares(variation);
    INFO("Dry " << some.x << ", bare " << some.y);
    // Patches here and there, with ground between them.
    CHECK(some.x > 0.1f);
    CHECK(some.x < 0.7f);
    CHECK(some.y > 0.03f);
    CHECK(some.y < 0.5f);
    CHECK(someExtremes.x < 0.05f);
    CHECK(someExtremes.y > 0.5f);
    // More of each where the look asks for more.
    Spot::TerrainVariation more = variation;
    more.dryness = 0.8f;
    more.bareness = 0.7f;
    const auto [most, mostExtremes] = shares(more);
    CHECK(most.x > some.x);
    CHECK(most.y > some.y);
    // Another seed moves them; colors and brightness leave them where they are.
    Spot::TerrainVariation reseeded = variation;
    reseeded.seed = 5;
    CHECK(reseeded.Sample({33.0f, 71.0f}) != variation.Sample({33.0f, 71.0f}));
    CHECK_FALSE(reseeded.HasSamePatches(variation));
    Spot::TerrainVariation recolored = variation;
    recolored.dryColor = Spot::Color::Red;
    recolored.macroVariation = 0.5f;
    CHECK(recolored.HasSamePatches(variation));

    // A terrain answers its look's, at the point along X and Z.
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Ground");
    auto& terrain = entity.AddComponent<Spot::Terrain>();
    terrain.heightmap = MakeSlope();
    terrain.size = {64.0f, 10.0f, 64.0f};
    terrain.look.variation = variation;
    CHECK(terrain.GetVariation({21.0f, 3.0f, 9.0f}) == variation.Sample({21.0f, 9.0f}));
}

namespace {

// Flat ground 64 meters across, from the origin, at a height of 1.
Spot::AssetRef<Spot::Heightmap> MakeFlat() {
    Spot::Heightmap heightmap{.columns = 33, .rows = 33, .samples = std::vector<std::uint16_t>(33 * 33, 32768)};
    return Spot::AssetRef<Spot::Heightmap>({}, std::make_shared<const Spot::Heightmap>(std::move(heightmap)));
}

Spot::Vector3 GetPlace(const Spot::TerrainFoliage::Plant& plant) {
    const Spot::Vector4& column = plant.transform.columns[3];
    return {column.x, column.y, column.z};
}

} // namespace

TEST_CASE("Terrain foliage grows the same plants in a cell every time, on the ground and as thick as asked",
          "[terrain][foliage]") {
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Ground");
    auto& terrain = entity.AddComponent<Spot::Terrain>();
    terrain.heightmap = MakeFlat();
    terrain.size = {64.0f, 2.0f, 64.0f};
    auto& foliage = entity.AddComponent<Spot::TerrainFoliage>();
    foliage.cellSize = 16.0f;
    foliage.layers.push_back({.density = 50.0f, .minScale = 0.5f, .maxScale = 1.5f, .sink = 0.1f});
    const auto plants = foliage.Grow(1, 2);
    // 50 per 100 square meters over 256 of them.
    CHECK(plants.size() > 100);
    CHECK(plants.size() < 160);
    for (const auto& plant : plants) {
        const Spot::Vector3 place = GetPlace(plant);
        CHECK(place.x >= 16.0f);
        CHECK(place.x <= 32.0f);
        CHECK(place.z >= 32.0f);
        CHECK(place.z <= 48.0f);
        CHECK(plant.scale >= 0.5f);
        CHECK(plant.scale <= 1.5f);
        // Sunk into the ground as deep as its scale makes it.
        CHECK(place.y == Approx(terrain.GetHeight(place) - 0.1f * plant.scale).margin(0.001f));
    }
    const auto again = foliage.Grow(1, 2);
    REQUIRE(again.size() == plants.size());
    for (std::size_t i = 0; i < plants.size(); ++i) {
        CHECK(GetPlace(again[i]) == GetPlace(plants[i]));
    }
    // Another cell grows other plants; another seed grows others in the same cell; none grow off the terrain.
    CHECK(GetPlace(foliage.Grow(2, 2).front()) != GetPlace(plants.front()));
    foliage.seed = 9;
    CHECK(GetPlace(foliage.Grow(1, 2).front()) != GetPlace(plants.front()));
    CHECK(foliage.Grow(8, 8).empty());
}

TEST_CASE("Terrain foliage grows only where its rules allow", "[terrain][foliage]") {
    Spot::Scene scene;
    auto& entity = scene.CreateEntity("Ground");
    auto& terrain = entity.AddComponent<Spot::Terrain>();
    terrain.heightmap = MakeSlope();
    terrain.size = {64.0f, 10.0f, 64.0f};
    terrain.look.slopeStart = 10.0f;
    terrain.look.slopeEnd = 15.0f;
    auto& foliage = entity.AddComponent<Spot::TerrainFoliage>();
    foliage.cellSize = 64.0f;
    foliage.layers.push_back({.density = 40.0f, .maxSlope = 12.0f});
    const auto count = [&] { return foliage.Grow(0, 0).size(); };
    const std::size_t everywhere = count();
    REQUIRE(everywhere > 800);
    // Off the bump's steep flanks, which are the second layer.
    for (const auto& plant : foliage.Grow(0, 0)) {
        CHECK(terrain.GetNormal(GetPlace(plant)).y > std::cos(12.5f / 57.2957795f));
    }
    foliage.layers[0].maxSlope = 90.0f;
    foliage.layers[0].terrainLayers = 2;
    const std::size_t steep = count();
    CHECK(steep > 0);
    CHECK(steep < everywhere / 4);
    for (const auto& plant : foliage.Grow(0, 0)) {
        CHECK(terrain.GetLayer(GetPlace(plant)) == 1);
    }
    foliage.layers[0].terrainLayers = 1;
    foliage.layers[0].maxSlope = 12.0f;

    // Between its heights.
    foliage.layers[0].minHeight = 3.0f;
    for (const auto& plant : foliage.Grow(0, 0)) {
        CHECK(terrain.GetHeight(GetPlace(plant)) >= 3.0f);
    }
    CHECK(count() < everywhere);
    foliage.layers[0].minHeight = -1.0e6f;

    // In clumps over part of the ground.
    foliage.layers[0].clumpCoverage = 0.3f;
    foliage.layers[0].clumpSize = 6.0f;
    const std::size_t clumped = count();
    CHECK(clumped < everywhere * 2 / 3);
    CHECK(clumped > everywhere / 20);
    foliage.layers[0].clumpCoverage = 1.0f;

    // Less on bare ground.
    terrain.look.variation = {.patchSize = 10.0f, .bareness = 0.8f};
    CHECK(count() < everywhere * 4 / 5);
    terrain.look.variation = {};

    // Off excluded places, keeping its clearance.
    foliage.excludedBoxes = {{20.0f, 20.0f, 6.0f, 6.0f}};
    foliage.excludedDiscs = {{50.0f, 50.0f, 5.0f}};
    auto& floor = scene.CreateEntity("Floor");
    floor.GetTransform().SetPosition({50.0f, 0.0f, 10.0f});
    floor.GetTransform().SetScale({10.0f, 1.0f, 4.0f});
    foliage.excludedEntities = {floor.GetId()};
    for (const auto& plant : foliage.Grow(0, 0)) {
        const Spot::Vector3 place = GetPlace(plant);
        const float clearance = 0.5f * plant.scale;
        CHECK((std::abs(place.x - 20.0f) > 6.0f + clearance - 0.001f ||
               std::abs(place.z - 20.0f) > 6.0f + clearance - 0.001f));
        CHECK(std::hypot(place.x - 50.0f, place.z - 50.0f) > 5.0f + clearance - 0.001f);
        CHECK((std::abs(place.x - 50.0f) > 5.0f + clearance - 0.001f ||
               std::abs(place.z - 10.0f) > 2.0f + clearance - 0.001f));
    }
}

TEST_CASE("Terrain colliders give physics the ground terrains draw", "[terrain][physics]") {
    Spot::Scene scene;
    auto& ground = scene.CreateEntity("Ground");
    ground.GetTransform().SetPosition({-32.0f, 2.0f, -32.0f});
    auto& terrain = ground.AddComponent<Spot::Terrain>();
    terrain.heightmap = MakeSlope();
    terrain.size = {64.0f, 10.0f, 64.0f};
    auto& collider = ground.AddComponent<Spot::TerrainCollider>();
    collider.SetHeightmap(terrain.heightmap);
    collider.SetSize(terrain.size);
    scene.Update(0.0f);
    auto& physics = scene.GetOrAddSystem<Spot::PhysicsWorld>();

    // Rays land on the ground where the terrain says it is, on the slope and on the bump.
    for (const Spot::Vector3 at :
         {Spot::Vector3{-20.0f, 0.0f, -25.0f}, Spot::Vector3{0.5f, 0.0f, 0.5f}, Spot::Vector3{25.0f, 0.0f, 20.0f}}) {
        const auto hit = physics.Raycast({at.x, 50.0f, at.z}, {0.0f, -1.0f, 0.0f}, 100.0f);
        REQUIRE(hit.has_value());
        CHECK(hit->entity == ground.GetId());
        CHECK(hit->point.y == Approx(terrain.GetHeight(at)).margin(0.03f));
    }
    // Past its edges there is nothing.
    CHECK_FALSE(physics.Raycast({40.0f, 50.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 100.0f).has_value());

    // A ball dropped on it comes to rest on it.
    auto& ball = scene.CreateEntity("Ball");
    ball.GetTransform().SetPosition({-25.0f, 10.0f, 25.0f});
    ball.AddComponent<Spot::SphereCollider>(0.5f);
    ball.AddComponent<Spot::Rigidbody>();
    for (int step = 0; step < 240; ++step) {
        scene.Update(1.0f / 60.0f);
    }
    const Spot::Vector3 rest = ball.GetTransform().GetWorldPosition();
    CHECK(rest.y > terrain.GetHeight(rest));
    CHECK(rest.y < terrain.GetHeight(rest) + 1.5f);
}
