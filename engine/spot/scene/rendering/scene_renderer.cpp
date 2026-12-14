#include "spot/scene/rendering/scene_renderer.h"
#include "spot/scene/rendering/render_hook_system.h"
#include "spot/scene/rendering/tilemap.h"
#include "spot/scene/ui/ui_system.h"

#include "spot/core/debug/profiler.h"

#include "spot/core/debug/log.h"
#include "spot/core/time/time.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/render_context.h"
#include "spot/render/debug_draw.h"
#include "spot/render/line_renderer.h"
#include "spot/render/particle_renderer.h"
#include "spot/render/renderer_2d.h"
#include "spot/render/renderer_3d.h"
#include "spot/scene/particles/particle_system.h"
#include "spot/scene/rendering/camera.h"
#include "spot/scene/rendering/post_processing.h"
#include "spot/scene/rendering/scene_drawing.h"
#include "spot/scene/rendering/sprite_renderer.h"
#include "spot/scene/rendering/text_renderer.h"
#include "spot/scene/scene.h"

#include "planar_mirror.frag.h"
#include "planar_mirror.vert.h"
#include "spot/graphics/pipeline.h"
#include "spot/scene/entity.h"
#include "spot/scene/rendering/planar_mirror.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Spot {

namespace {

constexpr TextureFormat HdrFormat = TextureFormat::Rgba16Float;

} // namespace

struct SceneRenderer::Mirrors {
    std::unique_ptr<Renderer3D> renderer;
    std::unique_ptr<Pipeline> pipeline;
    std::unique_ptr<Sampler> sampler;

    struct View {
        std::unique_ptr<Texture> color;
        std::unique_ptr<Texture> depth;
        Matrix4 world;
    };

    std::vector<View> views;
    std::size_t active = 0;
};

SceneRenderer::SceneRenderer(GraphicsDevice& device, const SceneRendererConfig& config)
    : m_device(device), m_format(config.targetFormat.value_or(device.GetWindowFormat())), m_sampleCount(1),
      m_background(config.background), m_tonemapping(config.tonemapping), m_grading(config.grading),
      m_bloomSettings(config.bloom), m_fxaaEnabled(config.fxaa), m_temporalEnabled(config.temporalAntialiasing),
      m_temporalSettings(config.temporalSettings), m_screenReflections(config.screenReflections.enabled),
      m_autoExposureEnabled(config.autoExposure), m_exposureSettings(config.exposureSettings),
      m_renderScale(std::isfinite(config.renderScale) ? std::clamp(config.renderScale, 0.25f, 1.0f) : 1.0f) {
    if (config.sampleCount > 1 && device.SupportsSampleCount(HdrFormat, config.sampleCount) &&
        device.SupportsSampleCount(TextureFormat::Depth32Float, config.sampleCount)) {
        m_sampleCount = config.sampleCount;
    }
    m_renderer3D = std::make_unique<Renderer3D>(
        device, Renderer3DConfig{.targetFormat = HdrFormat,
                                 .sampleCount = m_sampleCount,
                                 .hdr = true,
                                 .shadowMapSize = config.shadowMapSize,
                                 .shadowCascadeCount = config.shadowCascadeCount,
                                 .shadowDistance = config.shadowDistance,
                                 .localShadowMapSize = config.localShadowMapSize,
                                 .gpuCulling = config.gpuCulling,
                                 .depthPrepass = config.depthPrepass,
                                 .ambientOcclusion = config.ambientOcclusion,
                                 .volumetricClouds = config.volumetricClouds,
                                 .skyOcclusionSize = config.skyOcclusionSize,
                                 .skyOcclusionDistance = config.skyOcclusionDistance,
                                 .screenReflections = config.screenReflections,
                                 .irradianceProbesPerFrame = config.irradianceProbesPerFrame});
    m_sprites =
        std::make_unique<Renderer2D>(device, Renderer2DConfig{.targetFormat = HdrFormat, .sampleCount = m_sampleCount});
    m_particles = std::make_unique<ParticleRenderer>(
        device, ParticleRendererConfig{.targetFormat = HdrFormat, .sampleCount = m_sampleCount});
    m_interface = std::make_unique<Renderer2D>(device, Renderer2DConfig{.targetFormat = m_format});
    m_lines = std::make_unique<LineRenderer>(
        device, LineRendererConfig{.targetFormat = HdrFormat, .sampleCount = m_sampleCount});
    m_tonemapper = Tonemapper::Create(device, m_format);
    m_bloom = Bloom::Create(device, HdrFormat);
    m_fxaa = Fxaa::Create(device, m_format);
    m_autoExposure = AutoExposure::Create(device);
    // The shapes queued with DebugDraw, over the surfaces and hidden by them where they test depth.
    AddHook(RenderStage::AfterOpaque, [this](const RenderStageContext& stage) {
        if (DebugDraw::GetLines().empty()) {
            return;
        }
        auto pass = stage.context.BeginRenderPass(stage.pass);
        m_lines->Begin(pass, stage.viewProjection);
        m_lines->DrawLines(DebugDraw::GetLines());
        m_lines->End();
    });
}

SceneRenderer::~SceneRenderer() = default;

void SceneRenderer::ResetExposure() {
    if (m_autoExposure) {
        m_autoExposure->Reset();
    }
}

void SceneRenderer::ResetTemporalHistory() {
    if (m_temporal) {
        m_temporal->Reset();
    }
}

bool SceneRenderer::IsValid() const {
    return m_renderer3D->IsValid() && m_sprites->IsValid() && m_interface->IsValid() && m_lines->IsValid() &&
           m_tonemapper && m_bloom && m_fxaa;
}

void SceneRenderer::Render(RenderContext& context, Scene& scene, Texture* target) {
    SPOT_PROFILE_SCOPE("SceneRenderer::Render");
    const auto width = static_cast<std::uint32_t>(target ? target->GetWidth() : context.GetWidth());
    const auto height = static_cast<std::uint32_t>(target ? target->GetHeight() : context.GetHeight());
    if (!IsValid() || width == 0 || height == 0) {
        return;
    }

    const Camera* camera = FindMainCamera(scene);
    const bool sprites =
        scene.FindComponent<SpriteRenderer>() || scene.FindComponent<TextRenderer>() || scene.FindComponent<Tilemap>();
    bool particles = false;
    scene.ForEachComponent<ParticleSystem>([&](ParticleSystem& system) {
        particles = particles || (system.IsActiveAndEnabled() && !system.GetParticles().empty());
    });
    if (!camera && !m_warnedNoCamera) {
        m_warnedNoCamera = true;
        Log::GetEngineLogger().Warning("The scene has no enabled Camera to be seen through; it shows from the origin");
    }
    Camera3D view = camera ? camera->GetCamera3D() : Camera3D{};
    const bool pixelPerfect = view.orthographic && view.pixelPerfect.enabled && view.pixelPerfect.IsValid();
    // The scene is drawn at the render scale, then brought to the target's size by tonemapping; pixel-perfect cameras
    // keep every pixel.
    const float scale = pixelPerfect ? 1.0f : m_renderScale;
    const auto sceneWidth = std::max(static_cast<std::uint32_t>(std::lround(static_cast<float>(width) * scale)), 1u);
    const auto sceneHeight = std::max(static_cast<std::uint32_t>(std::lround(static_cast<float>(height) * scale)), 1u);
    const bool scaled = sceneWidth != width || sceneHeight != height;
    const Vector2 size{static_cast<float>(sceneWidth), static_cast<float>(sceneHeight)};
    const Vector2 outputSize{static_cast<float>(width), static_cast<float>(height)};
    if (m_temporalEnabled && !pixelPerfect && !m_temporal) {
        m_temporal = TemporalAntialiasing::Create(m_device);
    }
    // Everything drawn into the HDR image goes through the jittered camera, so its depth and colors agree.
    const bool temporal = m_temporalEnabled && !pixelPerfect && m_temporal;
    if (temporal) {
        view = m_temporal->BeginFrame(view, size, camera ? static_cast<const void*>(camera) : &scene);
    } else {
        ResetTemporalHistory();
    }

    const PostProcessing* look = PostProcessing::Find(std::array<Scene*, 1>{&scene});
    const bool meter = m_autoExposure && !pixelPerfect && (!view.orthographic || look) &&
                       (look ? look->autoExposure : m_autoExposureEnabled);
    TonemapSettings tonemapping = look ? look->GetTonemapping(std::array<Scene*, 1>{&scene}) : m_tonemapping;
    if (meter) {
        tonemapping = look ? look->GetTonemapping() : m_tonemapping;
        m_autoExposure->SetView(view, camera ? static_cast<const void*>(camera) : &scene);
    } else {
        ResetExposure();
    }
    if (pixelPerfect) {
        tonemapping.dither = false;
    }
    tonemapping.exposure *= m_adjustments.brightness;
    BloomSettings bloom = look ? look->GetBloom() : m_bloomSettings;
    bloom.intensity *= m_adjustments.bloom;
    GradingSettings grading = look ? look->GetGrading() : m_grading;
    grading.contrast *= m_adjustments.contrast;
    grading.vignette = 1.0f - (1.0f - grading.vignette) * (1.0f - m_adjustments.vignette);
    // FXAA reads the finished image, so it is tonemapped into a texture first.
    const bool fxaa = !pixelPerfect && m_fxaaEnabled;

    RenderStageContext stage{.device = m_device,
                             .context = context,
                             .stage = RenderStage::BeforeOpaque,
                             .camera = view,
                             .viewProjection = view.GetViewProjection(size),
                             .viewSize = size,
                             .pass = {},
                             .colorFormat = HdrFormat,
                             .sampleCount = m_sampleCount,
                             .depth = nullptr,
                             .sceneColor = nullptr};
    const auto runStage = [&](RenderStage at) {
        stage.stage = at;
        for (const Hook& hook : m_hooks) {
            if (hook.stage == at) {
                hook.hook(stage);
            }
        }
        scene.GetOrAddSystem<Spot::RenderHookSystem>().RunRenderHooks(stage);
    };

    if (m_mirrors) {
        m_mirrors->active = 0;
    }
    context.BeginGpuTimer("Mirrors");
    scene.ForEachComponent<PlanarMirror>([&](const PlanarMirror& mirror) {
        if (!mirror.IsVisible(view, size) || !((view.cullingMask >> mirror.GetEntity().GetLayer()) & 1u)) {
            return;
        }
        if (!m_mirrors) {
            m_mirrors = std::make_unique<Mirrors>();
            m_mirrors->renderer = std::make_unique<Renderer3D>(
                m_device,
                Renderer3DConfig{.targetFormat = HdrFormat, .hdr = true, .shadowMapSize = 0, .localShadowMapSize = 0});
            // The mirror sees the same scene, which the main renderer's probes light; capturing them again for it
            // would draw every probe once more, and keep refreshing them.
            m_mirrors->renderer->UseProbesOf(m_renderer3D.get());
            const auto vertex = m_device.CreateShader(Detail::Shaders::PlanarMirrorVert);
            const auto fragment = m_device.CreateShader(Detail::Shaders::PlanarMirrorFrag);
            if (vertex && fragment) {
                m_mirrors->pipeline = m_device.CreatePipeline(
                    {.vertexShader = vertex.get(),
                     .fragmentShader = fragment.get(),
                     .targetFormat = HdrFormat,
                     .depth = DepthState{.test = true, .write = true, .compare = CompareOp::LessOrEqual},
                     .sampleCount = m_sampleCount});
            }
            m_mirrors->sampler = m_device.CreateSampler();
        }
        if (!m_mirrors->pipeline || !m_mirrors->sampler || !m_mirrors->renderer->IsValid()) {
            return;
        }
        const auto index = m_mirrors->active;
        if (index == m_mirrors->views.size()) {
            m_mirrors->views.emplace_back();
        }
        auto& reflected = m_mirrors->views[index];
        const auto resolution = std::clamp(mirror.resolution, 64u, 2048u);
        if (!reflected.color || !reflected.depth || reflected.color->GetWidth() != resolution) {
            reflected.color = m_device.CreateTexture(
                {.width = resolution, .height = resolution, .format = HdrFormat, .renderTarget = true});
            reflected.depth = m_device.CreateTexture({.width = resolution,
                                                      .height = resolution,
                                                      .format = TextureFormat::Depth32Float,
                                                      .renderTarget = true});
        }
        if (!reflected.color || !reflected.depth) {
            return;
        }
        reflected.world = mirror.GetEntity().GetTransform().GetWorldMatrix();
        m_mirrors->renderer->Begin(context,
                                   {.target = reflected.color.get(),
                                    .clearColor = Color::Black,
                                    .depthTarget = reflected.depth.get(),
                                    .clearDepth = 1.0f},
                                   mirror.GetReflectionCamera(view));
        DrawScene(*m_mirrors->renderer, scene);
        m_mirrors->renderer->End();
        ++m_mirrors->active;
    });
    context.EndGpuTimer();

    const RenderGraphTexture output = m_graph.Import("Target", target);
    RenderGraphTexture hdr;
    RenderGraphTexture depth;
    RenderGraphTexture samples;
    // With several samples, each pass draws into the multisampled target and resolves it into the HDR image, keeping
    // the samples for the passes drawn over it.
    const auto hdrPass = [&](const RenderGraphResources& resources) {
        Texture* multisampled = samples.IsValid() ? resources.GetTexture(samples) : nullptr;
        const RenderPassDesc pass{.target = multisampled ? multisampled : resources.GetTexture(hdr),
                                  .depthTarget = resources.GetTexture(depth),
                                  .resolveTarget = multisampled ? resources.GetTexture(hdr) : nullptr,
                                  .keepSamples = multisampled != nullptr};
        stage.pass = pass;
        stage.depth = pass.depthTarget;
        stage.sceneColor = resources.GetTexture(hdr);
        return pass;
    };
    const auto drawsHdr = [&](RenderGraphBuilder& pass) {
        pass.Write(hdr);
        pass.Write(depth);
        if (samples.IsValid()) {
            pass.Write(samples);
        }
    };

    m_graph.AddPass(
        "Scene",
        [&](RenderGraphBuilder& pass) {
            hdr = pass.Create("HDR",
                              {.width = sceneWidth, .height = sceneHeight, .format = HdrFormat, .renderTarget = true});
            depth = pass.Create("Depth", {.width = sceneWidth,
                                          .height = sceneHeight,
                                          .format = TextureFormat::Depth32Float,
                                          .renderTarget = true,
                                          .sampleCount = m_sampleCount});
            if (m_sampleCount > 1) {
                samples = pass.Create("Samples", {.width = sceneWidth,
                                                  .height = sceneHeight,
                                                  .format = HdrFormat,
                                                  .renderTarget = true,
                                                  .sampleCount = m_sampleCount});
            }
            drawsHdr(pass);
        },
        [&](RenderGraphResources& resources) {
            const RenderPassDesc pass = hdrPass(resources);
            RenderPassDesc clear = pass;
            clear.clearColor = camera ? camera->GetBackground() : m_background;
            clear.clearDepth = 1.0f;
            context.BeginRenderPass(clear).End();
            runStage(RenderStage::BeforeOpaque);

            m_renderer3D->Begin(context, pass, view);
            DrawScene(*m_renderer3D, scene);
            if (temporal && m_screenReflections) {
                if (const std::optional<PreviousFrameData> previous = m_temporal->GetPreviousFrame()) {
                    m_renderer3D->DrawPreviousFrame(*previous);
                }
            }
            m_renderer3D->End();
            if (m_mirrors && m_mirrors->active > 0) {
                auto mirrorPass = context.BeginRenderPass(pass);
                mirrorPass.BindPipeline(*m_mirrors->pipeline);
                for (std::size_t i = 0; i < m_mirrors->active; ++i) {
                    const auto& reflected = m_mirrors->views[i];
                    const std::array matrices{stage.viewProjection, reflected.world};
                    mirrorPass.PushVertexUniforms(0, matrices);
                    mirrorPass.BindFragmentTexture(0, *reflected.color, *m_mirrors->sampler);
                    mirrorPass.Draw(6);
                }
            }
            runStage(RenderStage::AfterOpaque);
        });

    // Sprites go over the meshes, as 2D games draw them, without a depth target.
    if (sprites) {
        m_graph.AddPass("Sprites", drawsHdr, [&](RenderGraphResources& resources) {
            RenderPassDesc spriteDesc = hdrPass(resources);
            spriteDesc.depthTarget = nullptr;
            auto spritePass = context.BeginRenderPass(spriteDesc);
            m_sprites->Begin(spritePass, view, size);
            DrawScene(*m_sprites, scene);
            DrawWorldText(*m_sprites, scene, view);
            m_sprites->End();
        });
    }
    if (particles) {
        m_graph.AddPass("Particles", drawsHdr, [&](RenderGraphResources& resources) {
            const RenderPassDesc pass = hdrPass(resources);
            context.BeginGpuTimer("Particles");
            const Texture* particleDepth =
                m_sampleCount == 1 ? pass.depthTarget : m_renderer3D->RenderCameraDepth(context);
            m_particles->Begin(context, pass, view, size, particleDepth);
            DrawScene(*m_particles, scene);
            m_particles->End();
            context.EndGpuTimer();
        });
    }
    m_graph.AddPass("Transparent stages", drawsHdr, [&](RenderGraphResources& resources) {
        hdrPass(resources);
        runStage(RenderStage::AfterTransparent);
        runStage(RenderStage::BeforePostProcessing);
    });

    RenderGraphTexture tonemapped;
    m_graph.AddPass(
        "Post-processing",
        [&](RenderGraphBuilder& pass) {
            pass.Read(hdr);
            if (temporal) {
                pass.Read(depth);
            }
            if (fxaa) {
                tonemapped = pass.Create("Tonemapped",
                                         {.width = width, .height = height, .format = m_format, .renderTarget = true});
                pass.Write(tonemapped);
            } else {
                pass.Write(output);
            }
        },
        [&](RenderGraphResources& resources) {
            const Texture* resolved = nullptr;
            if (temporal) {
                context.BeginGpuTimer("Temporal antialiasing");
                // Multisampled depth is drawn again as one sample, or given as the ambient occlusion drew it.
                const Texture* sceneDepth =
                    m_sampleCount == 1 ? resources.GetTexture(depth) : m_renderer3D->RenderCameraDepth(context);
                if (sceneDepth) {
                    resolved = m_temporal->Render(context, *resources.GetTexture(hdr), *sceneDepth, m_temporalSettings);
                }
                context.EndGpuTimer();
            }
            const Texture& image = resolved ? *resolved : *resources.GetTexture(hdr);
            const Texture* metered =
                meter ? m_autoExposure->Render(context, image, look ? look->exposureSettings : m_exposureSettings,
                                               Time::GetUnscaledDeltaTime())
                      : nullptr;
            context.BeginGpuTimer("Bloom and tonemapping");
            const Texture* glow = pixelPerfect ? nullptr : m_bloom->Render(context, image, bloom);
            {
                // It covers the whole target.
                auto pass = context.BeginRenderPass({.target = resources.GetTexture(fxaa ? tonemapped : output)});
                m_tonemapper->Draw(pass, image, tonemapping, grading, glow, bloom, metered, scaled);
            }
            context.EndGpuTimer();
        });
    if (fxaa) {
        m_graph.AddPass(
            "FXAA",
            [&](RenderGraphBuilder& pass) {
                pass.Read(tonemapped);
                pass.Write(output);
            },
            [&](RenderGraphResources& resources) {
                auto pass = context.BeginRenderPass({.target = resources.GetTexture(output)});
                m_fxaa->Draw(pass, *resources.GetTexture(tonemapped));
            });
    }

    m_graph.AddPass(
        "Interface", [&](RenderGraphBuilder& pass) { pass.Write(output); },
        [&](RenderGraphResources& resources) {
            // From here on, into the target in its colors.
            stage.pass = {.target = resources.GetTexture(output)};
            stage.viewSize = outputSize;
            stage.colorFormat = m_format;
            stage.sampleCount = 1;
            stage.depth = nullptr;
            stage.sceneColor = nullptr;
            context.BeginGpuTimer("Interface");
            runStage(RenderStage::AfterPostProcessing);
            {
                auto interfacePass = context.BeginRenderPass(stage.pass);
                m_interface->Begin(interfacePass, UiSystem::ScreenCamera(outputSize), outputSize);
                scene.GetOrAddSystem<Spot::UiSystem>().DrawUi(*m_interface, outputSize);
                m_interface->End();
            }
            runStage(RenderStage::Overlay);
            context.EndGpuTimer();
        });

    m_graph.Execute(m_device, context);
}

RenderHookId SceneRenderer::AddHook(RenderStage stage, RenderHook hook) {
    const auto id = static_cast<RenderHookId>(m_nextHook++);
    m_hooks.push_back({id, stage, std::move(hook)});
    return id;
}

void SceneRenderer::RemoveHook(RenderHookId id) {
    std::erase_if(m_hooks, [id](const Hook& hook) { return hook.id == id; });
}

} // namespace Spot
