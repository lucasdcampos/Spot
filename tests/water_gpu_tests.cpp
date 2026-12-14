#include "rendering_application.h"

#include <spot.h>
#include <spot/assets/primitive_meshes.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using Spot::Tests::RequireGpu;

namespace {

using Image = std::vector<std::uint8_t>;

struct Color8 {
    float r;
    float g;
    float b;
};

// The mean color of a block of a 960 x 540 capture, in 0 to 255.
Color8 GetMean(const Image& pixels, int x0, int y0, int x1, int y1) {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const std::uint8_t* pixel = &pixels[static_cast<std::size_t>((y * 960 + x) * 4)];
            r += pixel[0];
            g += pixel[1];
            b += pixel[2];
            ++count;
        }
    }
    return {static_cast<float>(r / count), static_cast<float>(g / count), static_cast<float>(b / count)};
}

// How different two captures are over a block: the mean absolute difference of their channels.
float GetDifference(const Image& a, const Image& b, int x0, int y0, int x1, int y1) {
    double sum = 0.0;
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            for (int channel = 0; channel < 3; ++channel) {
                const auto at = static_cast<std::size_t>((y * 960 + x) * 4 + channel);
                sum += std::abs(static_cast<int>(a[at]) - static_cast<int>(b[at]));
                ++count;
            }
        }
    }
    return static_cast<float>(sum / count);
}

// A shore: the ground rises from the sea floor, 8 meters down, to a beach and dunes, along X, with a rocky patch.
std::shared_ptr<const Spot::Heightmap> MakeShore() {
    constexpr std::uint32_t Side = 129;
    Spot::Heightmap heights{.columns = Side, .rows = Side, .samples = std::vector<std::uint16_t>(Side * Side)};
    for (std::uint32_t z = 0; z < Side; ++z) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            // Meters along X from the sea edge, -128 to 128, where the shore is at 0.
            const float along = static_cast<float>(x) * 2.0f - 128.0f;
            float height;
            if (along < -40.0f) {
                height = -8.0f + (along + 128.0f) * 0.02f;
            } else if (along < 24.0f) {
                height = -6.2f + (along + 40.0f) * 0.115f;
            } else {
                height = 1.2f + (along - 24.0f) * 0.02f + 0.4f * std::sin(static_cast<float>(z) * 0.4f);
            }
            height += 0.08f * std::sin(static_cast<float>(x) * 0.9f + static_cast<float>(z) * 0.35f);
            heights.samples[z * Side + x] =
                static_cast<std::uint16_t>(std::clamp((height + 8.0f) / 16.0f, 0.0f, 1.0f) * 65535.0f);
        }
    }
    return std::make_shared<const Spot::Heightmap>(std::move(heights));
}

// A shore under a sky, with a sea, a rock, a post in the water and a lake behind the dunes.
struct WaterScene {
    explicit WaterScene(Spot::GraphicsDevice& device) {
        const std::shared_ptr<const Spot::Mesh> sphere =
            Spot::Mesh::Create(device, Spot::PrimitiveMeshes::CreateSphere());
        const std::shared_ptr<const Spot::Mesh> cube = Spot::Mesh::Create(device, Spot::PrimitiveMeshes::CreateCube());
        REQUIRE((sphere && cube));
        auto& ground = scene.CreateEntity("Shore");
        ground.GetTransform().SetPosition({-128.0f, -8.0f, -64.0f});
        auto& terrain = ground.AddComponent<Spot::Terrain>();
        terrain.heightmap = Spot::AssetRef<Spot::Heightmap>({}, MakeShore());
        terrain.size = {256.0f, 16.0f, 128.0f};
        terrain.look.layers[0].tint = {0.62f, 0.55f, 0.4f, 1.0f};
        terrain.look.layers[0].roughness = 0.95f;
        terrain.look.layers[2].tint = {0.5f, 0.45f, 0.34f, 1.0f};
        terrain.look.lowHeight = 0.0f;
        terrain.look.lowBlend = 3.0f;
        terrain.look.slopeStart = 80.0f;
        terrain.look.slopeEnd = 89.0f;

        auto& seaEntity = scene.CreateEntity("Sea");
        seaEntity.GetTransform().SetScale({4000.0f, 1.0f, 4000.0f});
        sea = &seaEntity.AddComponent<Spot::WaterBody>();
        sea->look = Spot::WaterLook::Sea();

        auto& rock = scene.CreateEntity("Rock");
        rock.GetTransform().SetPosition({-22.0f, -0.6f, 14.0f});
        rock.GetTransform().SetScale({4.0f, 2.6f, 3.5f});
        rock.AddComponent<Spot::MeshRenderer>(
            sphere, Spot::Material{.baseColor = {0.3f, 0.29f, 0.27f, 1.0f}, .roughness = 0.9f});
        auto& post = scene.CreateEntity("Post");
        post.GetTransform().SetPosition({-10.0f, 0.5f, 6.0f});
        post.GetTransform().SetScale({0.35f, 5.0f, 0.35f});
        post.AddComponent<Spot::MeshRenderer>(
            cube, Spot::Material{.baseColor = {0.35f, 0.24f, 0.14f, 1.0f}, .roughness = 0.8f});

        sun = &scene.CreateEntity("Sun");
        sun->AddComponent<Spot::DirectionalLight>();
        auto& look = sun->AddComponent<Spot::PostProcessing>();
        look.bloomConservesEnergy = true;
        look.bloomIntensity = 0.04f;
        sun->AddComponent<Spot::Fog>().density = 0.0006f;
        scene.CreateEntity("Sky").AddComponent<Spot::Sky>();
        camera = &scene.CreateEntity("Camera");
        camera->AddComponent<Spot::Camera>().SetFarPlane(8000.0f);
    }

    void SetSun(float elevation, float azimuth) {
        const float e = Spot::ToRadians(elevation);
        const float a = Spot::ToRadians(azimuth);
        const Spot::Vector3 toSun = {std::cos(e) * std::cos(a), std::sin(e), std::cos(e) * std::sin(a)};
        sun->GetTransform().SetRotation(Spot::Quaternion::LookRotation(-toSun));
    }

    void SetView(Spot::Vector3 position, Spot::Vector3 target) {
        camera->GetTransform().SetPosition(position);
        camera->GetTransform().SetRotation(Spot::Quaternion::LookRotation(target - position));
    }

    Spot::Scene scene;
    Spot::WaterBody* sea = nullptr;
    Spot::Entity* sun = nullptr;
    Spot::Entity* camera = nullptr;
};

Image RenderFrames(Spot::GraphicsDevice& device, Spot::SceneRenderer& renderer, WaterScene& water,
                   Spot::Texture& target, int frames, float step = 1.0f / 60.0f) {
    for (int frame = 0; frame < frames; ++frame) {
        water.scene.Update(step);
        auto* context = device.BeginOffscreenFrame(target);
        REQUIRE(context);
        renderer.Render(*context, water.scene, &target);
        device.EndFrame();
    }
    Image pixels = device.DownloadTexture(target);
    REQUIRE(pixels.size() == 960 * 540 * 4);
    return pixels;
}

} // namespace

TEST_CASE("Water is captured in fixed reference views, to compare changes to it against", "[gpu][water]") {
    RequireGpu();
    auto device = Spot::GraphicsDevice::CreateOffscreen({});
    REQUIRE(device);
    WaterScene water(*device);
    auto target = device->CreateTexture(
        {.width = 960, .height = 540, .format = Spot::TextureFormat::Rgba8Srgb, .renderTarget = true});
    REQUIRE(target);
    // As Rabble's highest preset draws: temporal antialiasing instead of multisampling, and reflections of the screen.
    Spot::SceneRenderer renderer(*device, {.targetFormat = Spot::TextureFormat::Rgba8Srgb,
                                           .sampleCount = 1,
                                           .temporalAntialiasing = true,
                                           .screenReflections = {.enabled = true}});
    REQUIRE(renderer.IsValid());
    const std::filesystem::path output(SPOT_WATER_REFERENCE_DIR);
    std::filesystem::create_directories(output);
    const auto save = [&](const Image& pixels, const char* name) {
        CHECK(Spot::Image(960, 540, pixels).SavePng(output / name));
    };

    struct View {
        const char* name;
        float elevation;
        float azimuth;
        Spot::Vector3 position;
        Spot::Vector3 target;
    };

    // Sea to the west (-X), the shore to the east.
    const std::array views{
        View{"sea_noon_shore.png", 62.0f, 120.0f, {26.0f, 3.5f, 0.0f}, {-120.0f, 0.0f, -10.0f}},
        View{"sea_golden_glitter.png", 12.0f, 180.0f, {18.0f, 2.2f, 10.0f}, {-200.0f, 4.0f, 10.0f}},
        View{"sea_sunset_horizon.png", 3.0f, 180.0f, {10.0f, 1.8f, 8.0f}, {-200.0f, 3.0f, 8.0f}},
        View{"sea_overcast_grazing.png", 35.0f, 60.0f, {-30.0f, 0.9f, 6.0f}, {-200.0f, 2.0f, -30.0f}},
        View{"sea_close_waves.png", 40.0f, 90.0f, {-14.0f, 1.2f, 4.0f}, {-60.0f, -0.5f, 0.0f}},
        View{"sea_overhead.png", 55.0f, 140.0f, {-28.0f, 28.0f, 6.0f}, {-26.0f, 0.0f, 5.0f}},
        View{"sea_night.png", -25.0f, 200.0f, {14.0f, 2.0f, 8.0f}, {-200.0f, 3.0f, 8.0f}},
        View{"sea_shoreline_foam.png", 50.0f, 120.0f, {14.0f, 3.0f, -4.0f}, {-6.0f, -0.4f, 10.0f}},
    };
    for (const View& view : views) {
        CAPTURE(view.name);
        water.SetSun(view.elevation, view.azimuth);
        water.SetView(view.position, view.target);
        save(RenderFrames(*device, renderer, water, *target, 24), view.name);
    }

    // Under the surface, looking at the post and the sea floor, and up at the surface.
    water.SetSun(55.0f, 120.0f);
    water.SetView({-20.0f, -2.0f, 8.0f}, {-8.0f, -2.5f, 6.0f});
    save(RenderFrames(*device, renderer, water, *target, 24), "underwater_level.png");
    water.SetView({-20.0f, -3.0f, 8.0f}, {-14.0f, 1.0f, 8.0f});
    save(RenderFrames(*device, renderer, water, *target, 24), "underwater_up.png");
}

TEST_CASE("Water reacts where things stir it, and not elsewhere", "[gpu][water]") {
    RequireGpu();
    auto device = Spot::GraphicsDevice::CreateOffscreen({});
    REQUIRE(device);
    auto target = device->CreateTexture(
        {.width = 960, .height = 540, .format = Spot::TextureFormat::Rgba8Srgb, .renderTarget = true});
    REQUIRE(target);
    Spot::SceneRenderer renderer(*device, {.targetFormat = Spot::TextureFormat::Rgba8Srgb});
    REQUIRE(renderer.IsValid());
    const std::filesystem::path output(SPOT_WATER_REFERENCE_DIR);
    std::filesystem::create_directories(output);

    // Standing in the shallows, looking down at the feet, with a calm sea: once left alone, once stirred.
    const auto setUp = [](WaterScene& water) {
        water.sea->look.waveHeight = 0.02f;
        water.sea->look.foam = 0.0f;
        water.SetSun(50.0f, 140.0f);
        water.SetView({-4.0f, 1.7f, 0.0f}, {-5.0f, 0.0f, 0.5f});
    };
    WaterScene calmScene(*device);
    WaterScene stirredScene(*device);
    setUp(calmScene);
    setUp(stirredScene);
    const Image calm = RenderFrames(*device, renderer, calmScene, *target, 12);
    const Image alike = RenderFrames(*device, renderer, stirredScene, *target, 12);
    CHECK(Spot::Image(960, 540, calm).SavePng(output / "stir_calm.png"));
    // The same water twice looks the same, so what differs afterward is what stirred it.
    CHECK(GetDifference(calm, alike, 0, 0, 960, 540) < 0.5f);

    // A step, a splash and a wake, with the feet at the middle of the view's lower half.
    stirredScene.sea->Wake({-5.5f, 0.0f, 0.0f}, {-5.0f, 0.0f, 0.4f}, 0.2f, -0.03f);
    stirredScene.sea->Splash({-5.4f, 0.0f, 1.0f}, 1.0f);
    stirredScene.sea->Splash({-6.2f, 0.0f, -0.6f}, 0.25f);
    const Image stirred = RenderFrames(*device, renderer, stirredScene, *target, 20);
    const Image untouched = RenderFrames(*device, renderer, calmScene, *target, 20);
    CHECK(Spot::Image(960, 540, stirred).SavePng(output / "stir_rings.png"));
    // Later, the rings have spread and faded.
    const Image later = RenderFrames(*device, renderer, stirredScene, *target, 360);
    const Image laterCalm = RenderFrames(*device, renderer, calmScene, *target, 360);
    CHECK(Spot::Image(960, 540, later).SavePng(output / "stir_later.png"));

    // Where they happened the water changed, and in the corner of the view away from them it did not.
    const float nearChange = GetDifference(untouched, stirred, 250, 150, 750, 500);
    const float awayChange = GetDifference(untouched, stirred, 800, 0, 960, 120);
    const float fadedChange = GetDifference(laterCalm, later, 250, 150, 750, 500);
    INFO("Near " << nearChange << ", away " << awayChange << ", faded " << fadedChange);
    CHECK(nearChange > 1.5f);
    CHECK(nearChange > awayChange * 3.0f);
    CHECK(fadedChange < nearChange * 0.5f);
}

TEST_CASE("Water holds still along the shore between frames, as antialiased as the ground", "[gpu][water]") {
    RequireGpu();
    auto device = Spot::GraphicsDevice::CreateOffscreen({});
    REQUIRE(device);
    auto target = device->CreateTexture(
        {.width = 960, .height = 540, .format = Spot::TextureFormat::Rgba8Srgb, .renderTarget = true});
    REQUIRE(target);
    // As Rabble's highest preset draws, whose temporal antialiasing flickered where the old water met the ground.
    Spot::SceneRenderer renderer(*device, {.targetFormat = Spot::TextureFormat::Rgba8Srgb,
                                           .sampleCount = 1,
                                           .temporalAntialiasing = true,
                                           .screenReflections = {.enabled = true}});
    REQUIRE(renderer.IsValid());
    WaterScene water(*device);
    // Frozen waves and a still camera, so that frames differ only by what flickers.
    water.sea->look.waveSpeed = 0.0f;
    water.sea->look.rippleStrength = 1.0f;
    water.SetSun(40.0f, 130.0f);
    water.SetView({16.0f, 3.0f, 0.0f}, {-14.0f, -1.0f, 4.0f});
    RenderFrames(*device, renderer, water, *target, 40, 0.0f);
    const Image first = RenderFrames(*device, renderer, water, *target, 1, 0.0f);
    const Image second = RenderFrames(*device, renderer, water, *target, 1, 0.0f);
    // The wet beach and the shallows take most of the lower half of the view.
    const float shore = GetDifference(first, second, 0, 300, 960, 540);
    const float all = GetDifference(first, second, 0, 0, 960, 540);
    INFO("Shore " << shore << ", all " << all);
    CHECK(shore < 1.0f);
    CHECK(all < 1.0f);
}

TEST_CASE("Water takes the color of the sea without turning it a flat blue", "[gpu][water]") {
    RequireGpu();
    auto device = Spot::GraphicsDevice::CreateOffscreen({});
    REQUIRE(device);
    WaterScene water(*device);
    auto target = device->CreateTexture(
        {.width = 960, .height = 540, .format = Spot::TextureFormat::Rgba8Srgb, .renderTarget = true});
    REQUIRE(target);
    Spot::SceneRenderer renderer(*device, {.targetFormat = Spot::TextureFormat::Rgba8Srgb});
    REQUIRE(renderer.IsValid());
    water.SetSun(55.0f, 120.0f);
    water.SetView({-40.0f, 14.0f, 6.0f}, {-90.0f, -1.0f, 6.0f});
    const Image image = RenderFrames(*device, renderer, water, *target, 6);
    // The sea in the middle of the view: a dark, desaturated blue-green, with reflections, not a saturated flat blue.
    const Color8 sea = GetMean(image, 300, 300, 660, 500);
    const float peak = std::max({sea.r, sea.g, sea.b});
    const float floor = std::min({sea.r, sea.g, sea.b});
    INFO("Sea " << sea.r << " " << sea.g << " " << sea.b);
    CHECK(peak > 20.0f);
    CHECK(peak < 200.0f);
    CHECK(sea.b >= sea.r);
    CHECK((peak - floor) / peak < 0.75f);
}

namespace {

// A surface that draws over the scene, and notes what it was given.
class RecordingSurface final : public Spot::CustomSurface {
public:
    bool DrawsOverScene() const override { return true; }

    void DrawLit(const Spot::SurfaceDrawContext& context) override {
        ++draws;
        if (context.sceneColor && context.sceneDepth) {
            gaveScene = true;
            width = context.sceneColor->GetWidth();
            mips = context.sceneColor->GetMipLevelCount();
            depthSamples = context.sceneDepth->GetSampleCount();
        }
    }

    int draws = 0;
    bool gaveScene = false;
    std::uint32_t width = 0;
    std::uint32_t mips = 0;
    std::uint32_t depthSamples = 0;
};

// An opaque surface in the same frame, which the opaque pass draws and the one over the scene does not.
class OpaqueSurface final : public Spot::CustomSurface {
public:
    void DrawLit(const Spot::SurfaceDrawContext& context) override {
        ++draws;
        sawScene = sawScene || context.sceneColor != nullptr;
    }

    int draws = 0;
    bool sawScene = false;
};

} // namespace

TEST_CASE("Surfaces over the scene are given what it drew, once, in the camera's view only", "[gpu][water]") {
    RequireGpu();
    auto device = Spot::GraphicsDevice::CreateOffscreen({});
    REQUIRE(device);
    constexpr std::uint32_t Size = 64;
    auto target = device->CreateTexture({.width = Size, .height = Size, .renderTarget = true});
    auto depth = device->CreateTexture(
        {.width = Size, .height = Size, .format = Spot::TextureFormat::Depth32Float, .renderTarget = true});
    REQUIRE((target && depth));
    Spot::Renderer3D renderer(*device, {.targetFormat = Spot::TextureFormat::Rgba8, .shadowMapSize = 0});
    const auto cube = Spot::Mesh::Create(*device, Spot::PrimitiveMeshes::CreateCube());
    REQUIRE(cube);
    RecordingSurface over;
    OpaqueSurface opaque;
    auto* context = device->BeginOffscreenFrame(*target);
    REQUIRE(context);
    Spot::Camera3D camera{.position = {0.0f, 0.0f, 4.0f}};
    camera.LookAt({0.0f, 0.0f, 0.0f});
    renderer.Begin(
        *context,
        {.target = target.get(), .clearColor = Spot::Color::Black, .depthTarget = depth.get(), .clearDepth = 1.0f},
        camera);
    renderer.DrawLight({.type = Spot::LightType::Ambient, .intensity = 0.5f});
    // A reflection probe is captured from six views of the scene, none of which has the surface in its pass.
    renderer.DrawReflectionProbe({.position = {0.0f, 0.0f, 0.0f}, .boxMin = {-5, -5, -5}, .boxMax = {5, 5, 5}});
    renderer.DrawMesh(*cube, Spot::Material{});
    renderer.DrawSurface(opaque);
    renderer.DrawSurface(over);
    renderer.End();
    device->EndFrame();
    CHECK(over.draws == 1);
    CHECK(over.gaveScene);
    CHECK(over.width == Size);
    CHECK(over.mips > 1);
    CHECK(over.depthSamples == 1);
    // The opaque one was drawn in the opaque pass, with nothing of the scene given; the other did not draw there.
    CHECK(opaque.draws >= 1);
    CHECK_FALSE(opaque.sawScene);
}
