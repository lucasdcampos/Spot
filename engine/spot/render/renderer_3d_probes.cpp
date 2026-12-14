#include "spot/render/renderer_3d_probes.h"

#include "spot/core/debug/log.h"
#include "spot/core/math/angles.h"
#include "spot/core/math/quaternion.h"

#include "probe_face.frag.h"
#include "probe_prefilter.frag.h"
#include "sky_irradiance.frag.h"
#include "volume_distance.frag.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace Spot::Detail {

namespace {

constexpr std::uint32_t AtlasColumns = 4;
constexpr std::uint32_t AtlasRows = static_cast<std::uint32_t>(Renderer3D::MaxReflectionProbes) / AtlasColumns;
// A tile holds its first level, a square, and the others in a row under it, each half the size of the one before.
constexpr std::uint32_t TileHeight = ProbeCaptureSize + ProbeCaptureSize / 2;
// The irradiance is projected from the capture's faces at this size, as the sky's is.
constexpr std::uint32_t IrradianceSamples = 16;
// A row of the irradiance holds nine spherical harmonics, then, for volume probes, the distances seen across each face.
constexpr std::uint32_t IrradianceColumns = 15;
constexpr std::uint32_t IrradianceRows =
    static_cast<std::uint32_t>(Renderer3D::MaxReflectionProbes + Renderer3D::MaxIrradianceProbes);
constexpr std::uint32_t VolumeFirstRow = static_cast<std::uint32_t>(Renderer3D::MaxReflectionProbes);

// The distance between neighboring probes along each axis.
Vector3 GetSpacing(const IrradianceVolumeData& volume) {
    const Vector3 size = volume.boxMax - volume.boxMin;
    return {size.x / static_cast<float>(volume.counts[0] - 1), size.y / static_cast<float>(volume.counts[1] - 1),
            size.z / static_cast<float>(volume.counts[2] - 1)};
}

bool HaveSameProbes(const IrradianceVolumeData& a, const IrradianceVolumeData& b) {
    return a.id == b.id && a.boxMin == b.boxMin && a.boxMax == b.boxMax && a.counts == b.counts;
}

// As surface_lighting.hlsl reads a probe.
struct ProbeUniforms {
    Vector4 boxMin;
    Vector4 boxMax;
    Vector4 position;
};

// How far the point is from the probe's box; 0 inside it.
float GetDistanceToBox(const ReflectionProbeData& probe, Vector3 point) {
    const float x = std::max({probe.boxMin.x - point.x, 0.0f, point.x - probe.boxMax.x});
    const float y = std::max({probe.boxMin.y - point.y, 0.0f, point.y - probe.boxMax.y});
    const float z = std::max({probe.boxMin.z - point.z, 0.0f, point.z - probe.boxMax.z});
    return std::sqrt(x * x + y * y + z * z);
}

float GetVolume(const ReflectionProbeData& probe) {
    return std::abs((probe.boxMax.x - probe.boxMin.x) * (probe.boxMax.y - probe.boxMin.y) *
                    (probe.boxMax.z - probe.boxMin.z));
}

} // namespace

ProbeRenderer::ProbeRenderer(Renderer3DState& state) : m_state(state) {
    GraphicsDevice& device = *state.device;
    m_facePass = FullscreenPass::Create(device, Shaders::ProbeFaceFrag, {.targetFormat = TextureFormat::Rgba16Float});
    m_prefilterPass =
        FullscreenPass::Create(device, Shaders::ProbePrefilterFrag, {.targetFormat = TextureFormat::Rgba16Float});
    m_irradiancePass =
        FullscreenPass::Create(device, Shaders::SkyIrradianceFrag, {.targetFormat = TextureFormat::Rgba16Float});
    m_distancePass =
        FullscreenPass::Create(device, Shaders::VolumeDistanceFrag, {.targetFormat = TextureFormat::Rgba16Float});
    // Shaders read it only for probes, so black stands in for both the atlas and the irradiance.
    m_noAtlas = device.CreateTexture({.width = 9, .height = 1, .format = TextureFormat::Rgba16Float});
    if (m_noAtlas) {
        device.UploadToTexture(*m_noAtlas, std::array<std::uint16_t, 9 * 4>{});
    }
    m_noProbes = device.CreateBuffer(BufferUsage::Storage, std::array<ProbeUniforms, 1>{});
}

bool ProbeRenderer::IsValid() const {
    return m_facePass && m_prefilterPass && m_irradiancePass && m_distancePass && m_noAtlas && m_noProbes;
}

ProbeRenderer::Entry* ProbeRenderer::FindEntry(std::uint64_t id) {
    const auto found = std::ranges::find(m_entries, id, &Entry::id);
    return found != m_entries.end() ? &*found : nullptr;
}

const ProbeRenderer::Entry* ProbeRenderer::FindEntry(std::uint64_t id) const {
    const auto found = std::ranges::find(m_entries, id, &Entry::id);
    return found != m_entries.end() ? &*found : nullptr;
}

ProbeRenderer::Entry* ProbeRenderer::AddEntry(std::uint64_t id) {
    const std::uint64_t frame = m_state.endCount + 1;
    if (m_entries.size() < Renderer3D::MaxReflectionProbes) {
        std::uint32_t tile = 0;
        while (std::ranges::any_of(m_entries, [tile](const Entry& entry) { return entry.tile == tile; })) {
            ++tile;
        }
        m_entries.push_back({.id = id, .tile = tile, .lastDrawn = frame});
        return &m_entries.back();
    }
    Entry* oldest = nullptr;
    for (Entry& entry : m_entries) {
        if (entry.lastDrawn != frame && (!oldest || entry.lastDrawn < oldest->lastDrawn)) {
            oldest = &entry;
        }
    }
    if (oldest) {
        *oldest = {.id = id, .tile = oldest->tile, .lastDrawn = frame};
    }
    return oldest;
}

void ProbeRenderer::Select(const std::vector<ReflectionProbeData>& probes) {
    m_probes = probes;
    const Vector3 eye = m_state.camera.position;
    std::ranges::stable_sort(m_probes, {},
                             [eye](const ReflectionProbeData& probe) { return GetDistanceToBox(probe, eye); });
    if (m_probes.size() > Renderer3D::MaxReflectionProbes) {
        if (!m_warnedAboutProbes) {
            Log::GetEngineLogger().Warning(
                "Renderer3D was given {} reflection probes in a frame, more than the {} it can use; the farthest are "
                "left out",
                m_probes.size(), Renderer3D::MaxReflectionProbes);
            m_warnedAboutProbes = true;
        }
        m_probes.resize(Renderer3D::MaxReflectionProbes);
    }
    // The probes of the frame keep their tiles first, so new ones only take those of probes no longer drawn.
    const std::uint64_t frame = m_state.endCount + 1;
    for (const ReflectionProbeData& probe : m_probes) {
        if (Entry* entry = FindEntry(probe.id)) {
            entry->lastDrawn = frame;
        }
    }
    std::erase_if(m_probes,
                  [this](const ReflectionProbeData& probe) { return !FindEntry(probe.id) && !AddEntry(probe.id); });
}

std::optional<ReflectionProbeData> ProbeRenderer::GetPendingCapture() const {
    const ReflectionProbeData* changed = nullptr;
    for (const ReflectionProbeData& probe : m_probes) {
        const Entry* entry = FindEntry(probe.id);
        if (!entry) {
            continue;
        }
        if (!entry->captured) {
            return probe;
        }
        if (!changed && (entry->capturedPosition != probe.position || entry->capturedVersion != probe.version)) {
            changed = &probe;
        }
    }
    return changed ? std::optional(*changed) : std::nullopt;
}

bool ProbeRenderer::IsCaptured(const ReflectionProbeData& probe) const {
    const Entry* entry = FindEntry(probe.id);
    return entry && entry->captured;
}

Camera3D ProbeRenderer::GetFaceCamera(const ReflectionProbeData& probe, std::uint32_t face, const Camera3D& camera) {
    // The main camera's planes and layers, so a capture holds what the view would show.
    Camera3D faceCamera = camera;
    faceCamera.projectionOverride.reset();
    faceCamera.jitter = {};
    faceCamera.position = probe.position;
    faceCamera.rotation = Quaternion::LookRotation(CubeFaces[face][0], CubeFaces[face][2]);
    faceCamera.fieldOfView = ToRadians(90.0f);
    faceCamera.nearPlane = std::min(camera.nearPlane, 0.05f);
    faceCamera.orthographic = false;
    faceCamera.pixelPerfect = {};
    return faceCamera;
}

bool ProbeRenderer::CreateCaptureTargets() {
    if (m_faceColor && m_faceDepth && m_environment && m_atlas && m_irradiance) {
        return true;
    }
    GraphicsDevice& device = *m_state.device;
    const TextureFormat format = m_state.config.targetFormat.value_or(device.GetWindowFormat());
    const std::uint32_t samples = m_state.config.sampleCount;
    m_faceColor = device.CreateTexture({.width = ProbeCaptureSize,
                                        .height = ProbeCaptureSize,
                                        .format = format,
                                        .renderTarget = true,
                                        .sampleCount = samples});
    m_faceResolved =
        samples > 1
            ? device.CreateTexture(
                  {.width = ProbeCaptureSize, .height = ProbeCaptureSize, .format = format, .renderTarget = true})
            : nullptr;
    m_faceDepth = device.CreateTexture({.width = ProbeCaptureSize,
                                        .height = ProbeCaptureSize,
                                        .format = m_state.config.depthFormat,
                                        .renderTarget = true,
                                        .sampleCount = samples});
    m_environment = device.CreateTexture({.width = ProbeCaptureSize,
                                          .height = ProbeCaptureSize,
                                          .format = TextureFormat::Rgba16Float,
                                          .type = TextureType::Cube,
                                          .renderTarget = true,
                                          .mipmaps = true});
    m_atlas = device.CreateTexture({.width = AtlasColumns * ProbeCaptureSize,
                                    .height = AtlasRows * TileHeight,
                                    .format = TextureFormat::Rgba16Float,
                                    .renderTarget = true});
    if (!m_faceColor || (samples > 1 && !m_faceResolved) || !m_faceDepth || !m_environment || !m_atlas ||
        !CreateIrradiance()) {
        m_faceColor.reset();
        m_faceResolved.reset();
        m_faceDepth.reset();
        m_environment.reset();
        m_atlas.reset();
        // The probes captured into the atlas went with it.
        m_entries.clear();
        return false;
    }
    return true;
}

bool ProbeRenderer::CreateIrradiance() {
    if (m_irradiance) {
        return true;
    }
    m_irradiance = m_state.device->CreateTexture({.width = IrradianceColumns,
                                                  .height = IrradianceRows,
                                                  .format = TextureFormat::Rgba16Float,
                                                  .renderTarget = true});
    if (!m_irradiance) {
        return false;
    }
    // Volume probes not captured yet are told by their alpha of 0.
    m_state.context->BeginRenderPass({.target = m_irradiance.get(), .clearColor = Color{0.0f, 0.0f, 0.0f, 0.0f}}).End();
    return true;
}

bool ProbeRenderer::CreateVolumeTargets() {
    if (m_volumeFaceColor && m_volumeFaceDepth && m_volumeDistanceDepth && m_volumeEnvironment && m_irradiance) {
        return true;
    }
    GraphicsDevice& device = *m_state.device;
    const TextureFormat format = m_state.config.targetFormat.value_or(device.GetWindowFormat());
    const std::uint32_t samples = m_state.config.sampleCount;
    m_volumeFaceColor = device.CreateTexture({.width = VolumeCaptureSize,
                                              .height = VolumeCaptureSize,
                                              .format = format,
                                              .renderTarget = true,
                                              .sampleCount = samples});
    m_volumeFaceResolved =
        samples > 1
            ? device.CreateTexture(
                  {.width = VolumeCaptureSize, .height = VolumeCaptureSize, .format = format, .renderTarget = true})
            : nullptr;
    m_volumeFaceDepth = device.CreateTexture({.width = VolumeCaptureSize,
                                              .height = VolumeCaptureSize,
                                              .format = m_state.config.depthFormat,
                                              .renderTarget = true,
                                              .sampleCount = samples});
    m_volumeDistanceDepth = device.CreateTexture({.width = VolumeCaptureSize,
                                                  .height = VolumeCaptureSize,
                                                  .format = TextureFormat::Depth32Float,
                                                  .renderTarget = true});
    m_volumeEnvironment = device.CreateTexture({.width = VolumeCaptureSize,
                                                .height = VolumeCaptureSize,
                                                .format = TextureFormat::Rgba16Float,
                                                .type = TextureType::Cube,
                                                .renderTarget = true,
                                                .mipmaps = true});
    if (!m_volumeFaceColor || (samples > 1 && !m_volumeFaceResolved) || !m_volumeFaceDepth || !m_volumeDistanceDepth ||
        !m_volumeEnvironment || !CreateIrradiance()) {
        m_volumeFaceColor.reset();
        m_volumeFaceResolved.reset();
        m_volumeFaceDepth.reset();
        m_volumeDistanceDepth.reset();
        m_volumeEnvironment.reset();
        return false;
    }
    return true;
}

std::uint32_t ProbeRenderer::GetVolumeProbeCount() const {
    return m_volume ? m_volume->counts[0] * m_volume->counts[1] * m_volume->counts[2] : 0;
}

void ProbeRenderer::SelectVolume(const std::optional<IrradianceVolumeData>& volume) {
    std::optional<IrradianceVolumeData> selected = volume;
    if (selected) {
        for (std::uint32_t& count : selected->counts) {
            count = std::max(count, 2u);
        }
        if (static_cast<std::size_t>(selected->counts[0]) * selected->counts[1] * selected->counts[2] >
            Renderer3D::MaxIrradianceProbes) {
            if (!m_warnedAboutProbes) {
                Log::GetEngineLogger().Warning("An irradiance volume has more than the {} probes Renderer3D can use",
                                               Renderer3D::MaxIrradianceProbes);
                m_warnedAboutProbes = true;
            }
            selected.reset();
        }
    }
    const bool same = selected && m_volume && HaveSameProbes(*selected, *m_volume);
    if (!same) {
        // Their rows are cleared, so the probes of another volume do not light this one before they are captured.
        if (m_volume && m_irradiance) {
            auto pass = m_state.context->BeginRenderPass({.target = m_irradiance.get()});
            pass.SetViewport({.x = 0.0f,
                              .y = static_cast<float>(VolumeFirstRow),
                              .width = static_cast<float>(IrradianceColumns),
                              .height = static_cast<float>(GetVolumeProbeCount())});
            pass.PushFragmentUniforms(
                0, std::array<Vector4, 5>{Vector4{}, Vector4{}, Vector4{}, Vector4{}, Vector4{0.0f, 0.0f, 0.0f, 1.0f}});
            const std::array inputs{FullscreenInput{m_state.whiteTexture.get(), m_state.clampSampler.get()}};
            m_distancePass->Draw(pass, inputs);
        }
        m_volumeVersions.clear();
        m_volumeFrames.clear();
    }
    m_volume = selected;
    m_volumeVersions.resize(GetVolumeProbeCount());
    m_volumeFrames.resize(GetVolumeProbeCount());
}

std::vector<std::uint32_t> ProbeRenderer::GetPendingVolumeCaptures(std::uint32_t count) const {
    std::vector<std::uint32_t> pending;
    if (!m_volume) {
        return pending;
    }
    const auto probes = static_cast<std::uint32_t>(m_volumeVersions.size());
    for (std::uint32_t i = 0; i < probes && pending.size() < count; ++i) {
        if (!m_volumeVersions[i]) {
            pending.push_back(i);
        }
    }
    for (std::uint32_t i = 0; i < probes && pending.size() < count; ++i) {
        if (m_volumeVersions[i] && *m_volumeVersions[i] != m_volume->version) {
            pending.push_back(i);
        }
    }
    if (m_volume->refresh && pending.size() < count) {
        std::vector<std::uint32_t> oldest(probes);
        for (std::uint32_t i = 0; i < probes; ++i) {
            oldest[i] = i;
        }
        std::ranges::stable_sort(oldest, {}, [this](std::uint32_t i) { return m_volumeFrames[i]; });
        for (const std::uint32_t i : oldest) {
            if (pending.size() >= count) {
                break;
            }
            if (std::ranges::find(pending, i) == pending.end()) {
                pending.push_back(i);
            }
        }
    }
    return pending;
}

bool ProbeRenderer::IsVolumeProbeCaptured(std::uint32_t probe) const {
    return probe < m_volumeVersions.size() && m_volumeVersions[probe].has_value();
}

Vector3 ProbeRenderer::GetVolumeProbePosition(std::uint32_t probe) const {
    const IrradianceVolumeData& volume = *m_volume;
    const std::uint32_t x = probe % volume.counts[0];
    const std::uint32_t y = probe / volume.counts[0] % volume.counts[1];
    const std::uint32_t z = probe / (volume.counts[0] * volume.counts[1]);
    const Vector3 step = GetSpacing(volume);
    return volume.boxMin +
           Vector3{static_cast<float>(x) * step.x, static_cast<float>(y) * step.y, static_cast<float>(z) * step.z};
}

float ProbeRenderer::GetVolumeViewDistance() const {
    return m_volume ? 4.0f * Length(GetSpacing(*m_volume)) : 0.0f;
}

std::optional<RenderPassDesc> ProbeRenderer::GetVolumeFaceTarget() {
    if (!CreateVolumeTargets()) {
        return std::nullopt;
    }
    return RenderPassDesc{.target = m_volumeFaceColor.get(),
                          .clearColor = Color::Black,
                          .depthTarget = m_volumeFaceDepth.get(),
                          .clearDepth = 1.0f,
                          .resolveTarget = m_volumeFaceResolved.get()};
}

void ProbeRenderer::FinishVolumeFace(std::uint32_t probe, std::uint32_t face, const Camera3D& faceCamera) {
    RenderContext& context = *m_state.context;
    const Texture& drawn = m_volumeFaceResolved ? *m_volumeFaceResolved : *m_volumeFaceColor;
    {
        auto pass = context.BeginRenderPass({.target = m_volumeEnvironment.get(), .targetLayer = face});
        const std::array inputs{FullscreenInput{&drawn, m_state.clampSampler.get()}};
        m_facePass->Draw(pass, inputs);
    }
    // Farther than about a cell and a half, what a probe sees no longer tells whether a point is behind it.
    const Vector3 spacing = GetSpacing(*m_volume);
    const float longest = 1.5f * Length(spacing);
    constexpr auto Size = static_cast<float>(VolumeCaptureSize);

    struct {
        Matrix4 inverseProjection;
        Vector4 params;
    } uniforms{Inverse(faceCamera.GetProjection({Size, Size})), {Size, std::max(longest, 0.01f), 0.0f, 0.0f}};

    auto pass = context.BeginRenderPass({.target = m_irradiance.get()});
    pass.SetViewport({.x = static_cast<float>(9 + face),
                      .y = static_cast<float>(VolumeFirstRow + probe),
                      .width = 1.0f,
                      .height = 1.0f});
    pass.PushFragmentUniforms(0, uniforms);
    const std::array inputs{FullscreenInput{m_volumeDistanceDepth.get(), m_state.nearestSampler.get()}};
    m_distancePass->Draw(pass, inputs);
}

void ProbeRenderer::FinishVolumeCapture(std::uint32_t probe) {
    RenderContext& context = *m_state.context;
    context.GenerateMipmaps(*m_volumeEnvironment);
    const FullscreenInput environment{m_volumeEnvironment.get(), m_state.clampSampler.get()};
    constexpr auto Size = static_cast<float>(VolumeCaptureSize);
    {
        // The first four harmonics only: surfaces read the volume's light to the first order.
        auto pass = context.BeginRenderPass({.target = m_irradiance.get()});
        pass.SetViewport({.x = 0.0f, .y = static_cast<float>(VolumeFirstRow + probe), .width = 4.0f, .height = 1.0f});
        pass.PushFragmentUniforms(0,
                                  Vector4{Size, std::log2(Size / static_cast<float>(IrradianceSamples)), 0.0f, 0.0f});
        m_irradiancePass->Draw(pass, {&environment, 1});
    }
    m_volumeVersions[probe] = m_volume->version;
    m_volumeFrames[probe] = m_state.endCount;
    ++m_state.stats.irradianceProbeCaptures;
}

VolumeUniforms ProbeRenderer::GetVolumeUniforms() const {
    const bool captured = m_volume && m_irradiance && std::ranges::any_of(m_volumeVersions, [](const auto& version) {
                              return version.has_value();
                          });
    if (!captured) {
        return {};
    }
    const Vector3 low{std::min(m_volume->boxMin.x, m_volume->boxMax.x),
                      std::min(m_volume->boxMin.y, m_volume->boxMax.y),
                      std::min(m_volume->boxMin.z, m_volume->boxMax.z)};
    const Vector3 high{std::max(m_volume->boxMin.x, m_volume->boxMax.x),
                       std::max(m_volume->boxMin.y, m_volume->boxMax.y),
                       std::max(m_volume->boxMin.z, m_volume->boxMax.z)};
    return {.boxMin = ToVector4(low, std::max(m_volume->blendDistance, 0.0f)),
            .boxMax = ToVector4(high, std::max(m_volume->intensity, 0.0f)),
            .counts = {m_volume->counts[0], m_volume->counts[1], m_volume->counts[2], VolumeFirstRow}};
}

std::optional<RenderPassDesc> ProbeRenderer::GetFaceTarget() {
    if (!CreateCaptureTargets()) {
        return std::nullopt;
    }
    return RenderPassDesc{.target = m_faceColor.get(),
                          .clearColor = Color::Black,
                          .depthTarget = m_faceDepth.get(),
                          .clearDepth = 1.0f,
                          .resolveTarget = m_faceResolved.get()};
}

void ProbeRenderer::FinishFace(std::uint32_t face) {
    const Texture& drawn = m_faceResolved ? *m_faceResolved : *m_faceColor;
    auto pass = m_state.context->BeginRenderPass({.target = m_environment.get(), .targetLayer = face});
    const std::array inputs{FullscreenInput{&drawn, m_state.clampSampler.get()}};
    m_facePass->Draw(pass, inputs);
}

void ProbeRenderer::FinishCapture(const ReflectionProbeData& probe) {
    Entry* entry = FindEntry(probe.id);
    if (!entry) {
        return;
    }
    RenderContext& context = *m_state.context;
    context.GenerateMipmaps(*m_environment);
    const FullscreenInput environment{m_environment.get(), m_state.clampSampler.get()};
    const float size = static_cast<float>(ProbeCaptureSize);
    const float levels = static_cast<float>(m_environment->GetMipLevelCount());
    const float tileX = static_cast<float>(entry->tile % AtlasColumns * ProbeCaptureSize);
    const float tileY = static_cast<float>(entry->tile / AtlasColumns * TileHeight);
    {
        // Into the probe's tile only, keeping the others' captures.
        auto pass = context.BeginRenderPass({.target = m_atlas.get()});
        for (std::uint32_t level = 0; level < ProbeLevels; ++level) {
            const float levelSize = static_cast<float>(ProbeCaptureSize >> level);
            pass.SetViewport({.x = tileX + (level == 0 ? 0.0f : size - 2.0f * levelSize),
                              .y = tileY + (level == 0 ? 0.0f : size),
                              .width = levelSize,
                              .height = levelSize});
            const float roughness = static_cast<float>(level) / static_cast<float>(ProbeLevels - 1);
            pass.PushFragmentUniforms(0, Vector4{roughness, size, levels, levelSize});
            m_prefilterPass->Draw(pass, {&environment, 1});
        }
    }
    {
        auto pass = context.BeginRenderPass({.target = m_irradiance.get()});
        pass.SetViewport({.x = 0.0f, .y = static_cast<float>(entry->tile), .width = 9.0f, .height = 1.0f});
        pass.PushFragmentUniforms(0,
                                  Vector4{size, std::log2(size / static_cast<float>(IrradianceSamples)), 0.0f, 0.0f});
        m_irradiancePass->Draw(pass, {&environment, 1});
    }
    entry->captured = true;
    entry->capturedPosition = probe.position;
    entry->capturedVersion = probe.version;
}

bool ProbeRenderer::Upload() {
    std::vector<std::pair<const ReflectionProbeData*, const Entry*>> captured;
    for (const ReflectionProbeData& probe : m_probes) {
        const Entry* entry = FindEntry(probe.id);
        if (entry && entry->captured) {
            captured.emplace_back(&probe, entry);
        }
    }
    // The smallest first, so a probe inside another lights what it holds.
    std::ranges::stable_sort(captured, {}, [](const auto& probe) { return GetVolume(*probe.first); });
    std::vector<ProbeUniforms> uniforms;
    uniforms.reserve(captured.size());
    for (const auto& [probe, entry] : captured) {
        const Vector3 low{std::min(probe->boxMin.x, probe->boxMax.x), std::min(probe->boxMin.y, probe->boxMax.y),
                          std::min(probe->boxMin.z, probe->boxMax.z)};
        const Vector3 high{std::max(probe->boxMin.x, probe->boxMax.x), std::max(probe->boxMin.y, probe->boxMax.y),
                           std::max(probe->boxMin.z, probe->boxMax.z)};
        // Reflections are projected from where the probe was captured, until it is captured where it is now.
        uniforms.push_back({.boxMin = ToVector4(low, std::max(probe->blendDistance, 0.0f)),
                            .boxMax = ToVector4(high, std::max(probe->intensity, 0.0f)),
                            .position = ToVector4(entry->capturedPosition, static_cast<float>(entry->tile))});
    }
    m_count = static_cast<std::uint32_t>(uniforms.size());
    m_state.stats.reflectionProbes = m_count;
    return UploadStorage(*m_state.device, m_buffer, uniforms);
}

Vector4 ProbeRenderer::GetAtlasUniforms() const {
    return {static_cast<float>(ProbeCaptureSize), static_cast<float>(AtlasColumns),
            1.0f / static_cast<float>(AtlasColumns * ProbeCaptureSize),
            1.0f / static_cast<float>(AtlasRows * TileHeight)};
}

void ProbeRenderer::Bind(RenderPass& pass, bool lit) const {
    const bool probes = lit && m_count > 0 && m_atlas && m_irradiance;
    const bool volume = GetVolumeUniforms().counts[3] != 0;
    pass.BindFragmentTexture(11, probes ? *m_atlas : *m_noAtlas, *m_state.clampSampler);
    pass.BindFragmentTexture(12, probes || volume ? *m_irradiance : *m_noAtlas, *m_state.clampSampler);
    pass.BindFragmentStorageBuffer(3, m_buffer ? *m_buffer : *m_noProbes);
}

} // namespace Spot::Detail
