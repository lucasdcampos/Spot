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
