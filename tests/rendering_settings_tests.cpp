#include <spot.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Maximum rendering quality reaches the scene renderer", "[settings]") {
    const auto maximum = Spot::RenderingSettings::MaximumQuality();
    Spot::SceneRendererConfig config;
    maximum.Apply(config);
    CHECK(config.sampleCount == 8);
    CHECK(config.shadowMapSize == 4096);
    CHECK(config.shadowCascadeCount == 4);
    CHECK(config.localShadowMapSize == 1024);
    CHECK(config.skyOcclusionSize == 1024);
    CHECK(config.skyOcclusionDistance == 128.0f);
    CHECK(config.ambientOcclusion.enabled);
    CHECK(config.volumetricClouds);
}

TEST_CASE("Rendering defaults use AgX and saved tonemappers retain their selection", "[settings]") {
    CHECK(Spot::RenderingSettings{}.tonemapping.op == Spot::TonemapOperator::AgX);
    CHECK(Spot::SceneRendererConfig{}.tonemapping.op == Spot::TonemapOperator::AgX);
    Spot::Scene scene;
    CHECK(scene.CreateEntity("Look").AddComponent<Spot::PostProcessing>().tonemapper == Spot::TonemapOperator::AgX);
    const auto older = Spot::GameSettings::LoadFromString(R"({"format":"spot-game","formatVersion":1})");
    REQUIRE(older);
    CHECK(older->sections.rendering.tonemapping.op == Spot::TonemapOperator::AgX);
    for (const auto op : {Spot::TonemapOperator::Aces, Spot::TonemapOperator::AgX, Spot::TonemapOperator::Linear}) {
        Spot::GameSettings settings;
        settings.sections.rendering.tonemapping.op = op;
        const auto loaded = Spot::GameSettings::LoadFromString(settings.SaveToString());
        REQUIRE(loaded);
        CHECK(loaded->sections.rendering.tonemapping.op == op);
    }
}

TEST_CASE("Metered exposure defaults and scene controls survive serialization", "[settings][exposure]") {
    CHECK(Spot::SceneRendererConfig{}.autoExposure);
    Spot::Scene scene;
    auto& look = scene.CreateEntity("Look").AddComponent<Spot::PostProcessing>();
    CHECK(look.autoExposure);
    look.exposure = 1.5f;
    look.exposureSettings = {.minExposure = 0.5f,
                             .maxExposure = 6.0f,
                             .lightAdaptation = 4.0f,
                             .darkAdaptation = 0.8f,
                             .lowPercentile = 0.1f,
                             .highPercentile = 0.9f,
                             .centerWeight = 0.5f};
    Spot::Scene loaded;
    REQUIRE(loaded.LoadFromString(scene.SaveToString()));
    const auto* saved = loaded.FindComponent<Spot::PostProcessing>();
    REQUIRE(saved);
    CHECK(saved->autoExposure);
    CHECK(saved->exposure == 1.5f);
    CHECK(saved->exposureSettings == look.exposureSettings);
}

TEST_CASE("Runtime rendering changes preserve game input rebinds and project defaults", "[ui][settings]") {
    Spot::GameSettings game;
    game.sections.rendering.msaaSamples = 4;
    Spot::Application app({.game = game, .graphics = {.enabled = false}});
    app.GetInputActions().Add("Jump", Spot::InputActionType::Button).Bind(Spot::InputControl::Of(Spot::Key::Space));
    app.GetInputActions().SetDefaults();
    REQUIRE(app.GetInputActions().Rebind("Jump", 0, Spot::InputControl::Of(Spot::Key::J)));
    const auto revision = app.GetRenderingRevision();
    auto rendering = app.GetRenderingSettings();
    rendering.msaaSamples = 1;
    rendering.shadowMapSize = 0;
    app.SetRenderingSettings(rendering);
    CHECK(app.GetRenderingRevision() > revision);
    CHECK(app.GetRenderingSettings().msaaSamples == 1);
    CHECK(app.GetGameSettings()->sections.rendering.msaaSamples == 4);
    CHECK(app.GetInputActions().IsRebound("Jump"));
    CHECK(app.GetInputActions().Find("Jump")->bindings.front().control == Spot::InputControl::Of(Spot::Key::J));
}

TEST_CASE("Display adjustments change without making the renderer again", "[ui][settings]") {
    Spot::Application app({.graphics = {.enabled = false}});
    const auto revision = app.GetRenderingRevision();
    CHECK(app.GetDisplayAdjustments() == Spot::DisplayAdjustments{});
    app.SetDisplayAdjustments({.brightness = 1.25f, .contrast = 0.9f, .bloom = 0.0f});
    CHECK(app.GetDisplayAdjustments().brightness == 1.25f);
    CHECK(app.GetDisplayAdjustments().bloom == 0.0f);
    CHECK(app.GetRenderingRevision() == revision);
}
