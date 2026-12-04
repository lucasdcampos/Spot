#include "spot/render/renderer_3d_shadows.h"

#include "spot/core/debug/profiler.h"

#include "fullscreen.vert.h"
#include "shadow.frag.h"
#include "shadow.vert.h"
#include "shadow_cutout.frag.h"
#include "skinned_shadow.vert.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <tuple>

namespace Spot::Detail {

namespace {

// Takes world positions to the UVs of a shadow tile, Y down, keeping the depth.
const Matrix4 TileFromClip = Matrix4::Translation({0.5f, 0.5f, 0.0f}) * Matrix4::Scale({0.5f, -0.5f, 1.0f});

// Whether the two commands cast the same shadow but for their transforms: depth alone, or cut out the same way.
bool HaveSameShadow(const auto& a, const auto& b) {
    if (a.instanceBuffer || b.instanceBuffer || (a.skinCount != 0) != (b.skinCount != 0) || a.mesh != b.mesh ||
        a.firstIndex != b.firstIndex || a.indexCount != b.indexCount || a.doubleSided != b.doubleSided ||
        a.mirrored != b.mirrored || a.alphaMode != b.alphaMode) {
        return false;
    }
    return a.alphaMode != AlphaMode::Cutout || a.look == b.look;
}

// Sums up what a caster looks like to a shadow, so a view can tell whether any of its casters changed since it was
// drawn. A view adds up those of its casters, which come in the order of the camera's distance, whatever it is.
class ShadowLook {
public:
    std::uint64_t Get() const { return m_value; }

    void Add(std::uint64_t word) {
        m_value =
            std::rotl(m_value ^ (word * 0x9E3779B97F4A7C15ull), 27) * 0xC2B2AE3D27D4EB4Full + 0x165667B19E3779F9ull;
    }
    void Add(const void* data, std::size_t size) {
        const auto* bytes = static_cast<const std::byte*>(data);
        for (std::size_t i = 0; i < size; i += sizeof(std::uint64_t)) {
            std::uint64_t word = 0;
            std::memcpy(&word, bytes + i, std::min(sizeof(word), size - i));
            Add(word);
        }
    }
    void Add(const void* pointer) { Add(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer))); }

    // The shape of the command's mesh it casts, and how; its transform is the instance's.
    void AddShape(const DrawCommand& command) {
        Add(static_cast<const void*>(command.mesh));
        Add(command.firstIndex | static_cast<std::uint64_t>(command.indexCount) << 32);
        Add(static_cast<std::uint64_t>(command.alphaMode) | (command.doubleSided ? 1ull << 8 : 0) |
            (command.mirrored ? 1ull << 9 : 0) | (command.nearestFiltering ? 1ull << 10 : 0));
        if (command.alphaMode == AlphaMode::Cutout) {
            Add(static_cast<const void*>(command.textures[0]));
            Add(std::bit_cast<std::uint32_t>(command.color.a) |
                static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(command.alphaCutoff)) << 32);
        }
    }

private:
    std::uint64_t m_value = 0x84222325CBF29CE4ull;
};

// Whether the lights see the same views to cast their shadows in.
bool HaveSameShadowViews(const LightData& a, const LightData& b) {
    return a.type == b.type && a.position == b.position && a.range == b.range &&
           (a.type != LightType::Spot || (a.direction == b.direction && a.outerConeAngle == b.outerConeAngle));
}

std::size_t GetTileCount(const LightData& light) {
    return light.type == LightType::Point ? 6 : 1;
}

// The sun's cascades and the sky's occlusion leave out casters whose bounds' radius is under this many of their texels,
// a texel and a half across: their shadows, filtered over more texels than they cover, would hardly show, and far
// cascades hold many such small things.
constexpr float MinCasterTexels = 0.75f;

// The main view's cascades from this one on take turns being drawn; see DrawCascades().
constexpr std::uint32_t FirstSharedCascade = 2;
// How much larger than their slice's sphere those cascades are drawn, so the camera can turn and move a little while
// one is kept, at that share fewer texels per meter.
constexpr float SharedCascadeMargin = 0.1f;
// The cosine of the angle the light may have turned since a kept cascade was drawn, a quarter of a degree.
constexpr float RecastCosine = 0.99999f;

// How many frames the main view keeps the sky's occlusion while its camera stays near where it was drawn.
constexpr std::uint32_t SkyOcclusionInterval = 4;

constexpr std::uint32_t LocalShadowColumns = 4;
constexpr std::uint32_t LocalShadowRows = Renderer3D::MaxShadowTiles / LocalShadowColumns;

Vector4 GetLocalShadowLayout(std::uint32_t size) {
    return {static_cast<float>(LocalShadowColumns), static_cast<float>(LocalShadowRows),
            1.0f / static_cast<float>(LocalShadowColumns * size), 1.0f / static_cast<float>(LocalShadowRows * size)};
}

} // namespace

ShadowRenderer::ShadowRenderer(Renderer3DState& state) : m_state(state) {
    GraphicsDevice& device = *state.device;
    const auto shadowVertexShader = device.CreateShader(Shaders::ShadowVert);
    const auto shadowFragmentShader = device.CreateShader(Shaders::ShadowFrag);
    const auto cutoutShadowFragmentShader = device.CreateShader(Shaders::ShadowCutoutFrag);
    if (shadowVertexShader && shadowFragmentShader && cutoutShadowFragmentShader) {
        PipelineDesc desc{
            .vertexShader = shadowVertexShader.get(),
            .fragmentShader = shadowFragmentShader.get(),
            .vertexBuffers = {{.stride = sizeof(MeshVertex),
                               .attributes = {{0, VertexFormat::Float3, offsetof(MeshVertex, position)},
                                              {1, VertexFormat::Float2, offsetof(MeshVertex, uv)}}}},
            .cullMode = CullMode::Back,
            .depthOnly = true,
            // Surfaces sloping away from the light cover the most depth per texel, and so need the most bias.
            .depth = DepthState{.format = TextureFormat::Depth32Float, .biasSlope = 1.5f, .clamp = true},
        };
        m_pipeline = device.CreatePipeline(desc);
        desc.cullMode = CullMode::Front;
        m_mirroredPipeline = device.CreatePipeline(desc);
        desc.cullMode = CullMode::None;
        m_doubleSidedPipeline = device.CreatePipeline(desc);
        desc.fragmentShader = cutoutShadowFragmentShader.get();
        m_doubleSidedCutoutPipeline = device.CreatePipeline(desc);
        desc.cullMode = CullMode::Back;
        m_cutoutPipeline = device.CreatePipeline(desc);
        desc.cullMode = CullMode::Front;
        m_mirroredCutoutPipeline = device.CreatePipeline(desc);
    }

    const auto skinnedShadow = device.CreateShader(Shaders::SkinnedShadowVert);
    if (skinnedShadow && shadowFragmentShader && cutoutShadowFragmentShader) {
        for (std::size_t i = 0; i < m_skinnedPipelines.size(); ++i) {
            m_skinnedPipelines[i] = device.CreatePipeline(
                {.vertexShader = skinnedShadow.get(),
                 .fragmentShader = i >= 3 ? cutoutShadowFragmentShader.get() : shadowFragmentShader.get(),
                 .vertexBuffers = {{.stride = sizeof(MeshVertex),
                                    .attributes = {{0, VertexFormat::Float3, offsetof(MeshVertex, position)},
                                                   {1, VertexFormat::Float2, offsetof(MeshVertex, uv)}}},
                                   Mesh::GetSkinLayout(2)},
                 .cullMode = i % 3 == 0   ? CullMode::Back
                             : i % 3 == 1 ? CullMode::Front
                                          : CullMode::None,
                 .depthOnly = true,
                 .depth = DepthState{.format = TextureFormat::Depth32Float, .biasSlope = 1.5f, .clamp = true}});
        }
    }
    // A triangle over the viewport, which the viewport's depth range then puts at the far plane.
    const auto fullscreen = device.CreateShader(Shaders::FullscreenVert);
    if (fullscreen && shadowFragmentShader) {
        m_clearTilePipeline = device.CreatePipeline(
            {.vertexShader = fullscreen.get(),
             .fragmentShader = shadowFragmentShader.get(),
             .depthOnly = true,
             .depth = DepthState{.format = TextureFormat::Depth32Float, .compare = CompareOp::Always}});
    }
    m_sampler = device.CreateSampler({.compare = CompareOp::LessOrEqual});
    m_noShadows =
        device.CreateTexture({.width = 1, .height = 1, .format = TextureFormat::Depth32Float, .renderTarget = true});
}

bool ShadowRenderer::IsValid() const {
    return std::ranges::all_of(m_skinnedPipelines, [](const auto& p) { return !!p; }) && m_pipeline &&
           m_doubleSidedPipeline && m_cutoutPipeline && m_doubleSidedCutoutPipeline && m_mirroredPipeline &&
           m_mirroredCutoutPipeline && m_sampler && m_noShadows;
}

void ShadowRenderer::Bind(RenderPass& pass) const {
    pass.BindFragmentTexture(1, m_cascadeShadows ? *m_cascadeShadows : *m_noShadows, *m_sampler);
    pass.BindFragmentTexture(2, m_localShadows ? *m_localShadows : *m_noShadows, *m_sampler);
    pass.BindFragmentTexture(9, m_skyOcclusionDrawn ? *m_skyOcclusion : *m_noShadows, *m_sampler);
}

void ShadowRenderer::Draw(SelectedLights& lights, ShadowUniforms& shadows, bool skyOcclusion) {
    SPOT_PROFILE_SCOPE("Renderer3D::DrawShadows");
    // Shadow views go through the casters in one order, kept for the frame.
    m_order.clear();
    for (std::size_t i = 0; i < m_state.commands.size(); ++i) {
        // Transparent surfaces let light through, so they cast no shadow.
        if (m_state.commands[i].castsShadows && m_state.commands[i].alphaMode != AlphaMode::Transparent) {
            m_order.push_back(static_cast<std::uint32_t>(i));
        }
    }
    const auto shadowKey = [this](std::uint32_t index) {
        const DrawCommand& c = m_state.commands[index];
        const bool cutout = c.alphaMode == AlphaMode::Cutout;
        return std::make_tuple(c.doubleSided, c.mirrored, cutout, cutout ? c.look : 0u, c.mesh, c.firstIndex);
    };
    std::ranges::stable_sort(m_order, [&](std::uint32_t a, std::uint32_t b) { return shadowKey(a) < shadowKey(b); });
    // Views record their draws before their casters reach the GPU, which takes one upload at the end. The buffer has
    // room for every view to draw every caster, so it never has to grow while draws refer to it, and starts in fresh
    // memory, so views drawn by an earlier End() in the frame keep their own.
    m_frameCasters.clear();
    m_worldRuns.clear();
    std::size_t shadowInstances = 0;
    for (const std::uint32_t index : m_order) {
        shadowInstances += m_state.commands[index].instanceCount;
    }
    // The sky's occlusion is one more view.
    const std::size_t maxCasters = (MaxShadowCascades + Renderer3D::MaxShadowTiles + 1) * shadowInstances + 1;
    if (!m_casters || m_casters->GetSize() < maxCasters * sizeof(std::uint32_t)) {
        m_casters = m_state.device->CreateBuffer(
            {.usage = BufferUsage::Storage, .size = static_cast<std::uint32_t>(maxCasters * sizeof(std::uint32_t))});
    }
    if (!m_casters) {
        return;
    }
    m_state.device->UploadToBuffer(*m_casters, std::array<std::uint32_t, 1>{}, 0, UploadMode::Discard);
    DrawViews(lights, shadows, skyOcclusion);
    // Smaller than the buffer, so it fills the memory the draws were recorded with instead of moving to new memory.
    if (!m_frameCasters.empty()) {
        m_state.device->UploadToBuffer(*m_casters, m_frameCasters, 0, UploadMode::Preserve);
    }
}

void ShadowRenderer::DrawViews(SelectedLights& lights, ShadowUniforms& shadows, bool skyOcclusion) {
    if (!m_noShadowsCleared) {
        m_state.context->BeginRenderPass({.depthTarget = m_noShadows.get(), .clearDepth = 1.0f, .depthOnly = true});
        m_noShadowsCleared = true;
    }
    m_skyOcclusionDrawn = false;
    if (m_state.commands.empty() && m_state.surfaces.empty()) {
        return;
    }
    if (skyOcclusion && m_state.config.skyOcclusionSize > 0) {
        m_skyOcclusionDrawn = DrawSkyOcclusion(shadows);
    }
    if (m_state.config.shadowMapSize > 0) {
        for (std::size_t i = 0; i < lights.lights.size(); ++i) {
            const LightData& light = *lights.lights[i];
            if (light.type == LightType::Directional && light.castsShadows && light.direction != Vector3{}) {
                if (DrawCascades(light, shadows)) {
                    lights.shadows[i] = 0.0f;
                }
                break;
            }
        }
    }
    if (m_state.config.localShadowMapSize > 0) {
        DrawLocalShadows(lights, shadows);
    }
}

bool ShadowRenderer::DrawCascades(const LightData& light, ShadowUniforms& shadows) {
    const std::uint32_t count = std::clamp(m_state.config.shadowCascadeCount, 1u, MaxShadowCascades);
    const std::uint32_t size = m_state.config.shadowMapSize;
    const std::uint32_t columns = count > 1 ? 2 : 1;
    const std::uint32_t rows = count > 2 ? 2 : 1;
    if (!m_cascadeShadows || m_cascadeShadows->GetWidth() != columns * size ||
        m_cascadeShadows->GetHeight() != rows * size) {
        m_cascades = {};
        m_cascadeShadows = m_state.device->CreateTexture({.width = columns * size,
                                                          .height = rows * size,
                                                          .format = TextureFormat::Depth32Float,
                                                          .renderTarget = true});
        if (!m_cascadeShadows) {
            return false;
        }
    }

    // Captures draw one cascade in the same atlas, which keeps the main view's layout.
    const std::uint32_t drawn = m_state.capturing ? 1u : count;
    const float nearPlane = m_state.camera.nearPlane;
    const auto ends =
        GetCascadeEnds(nearPlane, std::min(m_state.config.shadowDistance, m_state.camera.farPlane), drawn);
    const Vector3 forward = m_state.camera.GetForward();
    shadows.cascadeEnds = {ends[0], ends[1], ends[2], ends[3]};
    shadows.cameraForward = {forward.x, forward.y, forward.z, static_cast<float>(drawn)};
    shadows.cascadeLayout = {static_cast<float>(columns), static_cast<float>(rows),
                             1.0f / static_cast<float>(columns * size), 1.0f / static_cast<float>(rows * size)};

    // The main view's far cascades, which hold most of the casters, take turns: each is drawn around a sphere a little
    // larger than its slice, and kept in the next frame, rather than drawn, while the slice is still inside what it
    // holds and the light has hardly turned, so none is ever more than a frame old. Near cascades, and captures, are
    // drawn every time.
    const bool amortized = !m_state.capturing && m_clearTilePipeline && drawn > FirstSharedCascade;
    std::array<BoundingSphere, MaxShadowCascades> bounds{};
    std::array<bool, MaxShadowCascades> kept{};
    bool allKeepable = amortized;
    for (std::uint32_t cascade = 0; cascade < drawn; ++cascade) {
        const float start = cascade == 0 ? nearPlane : ends[cascade - 1];
        bounds[cascade] = GetCascadeBounds(m_state.camera, m_state.aspectRatio, start, ends[cascade]);
        const CascadeContent& content = m_cascades[cascade];
        if (amortized && cascade >= FirstSharedCascade) {
            kept[cascade] = content.valid && content.age == 0 && content.size == size &&
                            Length(bounds[cascade].center - content.bounds.center) + bounds[cascade].radius <=
                                content.bounds.radius &&
                            Dot(content.lightDirection, light.direction) >=
                                RecastCosine * Length(content.lightDirection) * Length(light.direction);
            allKeepable = allKeepable && kept[cascade];
        }
    }
    // When every far cascade could be kept, the first is drawn, and the others take their turns after it.
    if (allKeepable) {
        kept[FirstSharedCascade] = false;
    }
    std::array<ShadowView, MaxShadowCascades> views{};
    std::array<std::uint32_t, MaxShadowCascades> surfaceViews{};
    std::uint32_t keptCount = 0;
    for (std::uint32_t cascade = 0; cascade < drawn; ++cascade) {
        CascadeContent& content = m_cascades[cascade];
        if (kept[cascade]) {
            ++content.age;
            ++keptCount;
            views[cascade] = content.view;
            continue;
        }
        BoundingSphere drawnBounds = bounds[cascade];
        if (amortized && cascade >= FirstSharedCascade) {
            drawnBounds.radius = std::ceil(drawnBounds.radius * (1.0f + SharedCascadeMargin) * 16.0f) / 16.0f;
        }
        views[cascade] = GetCascadeView(drawnBounds, light.direction, size);
        content = {.valid = amortized && cascade >= FirstSharedCascade,
                   .bounds = drawnBounds,
                   .lightDirection = light.direction,
                   .size = size,
                   .age = 0,
                   .view = views[cascade]};
        surfaceViews[cascade] =
            m_state.PrepareSurfaces(*m_state.context, SurfacePass::Shadow, views[cascade].viewProjection, true);
    }
    Profiler::Count("Shadow cascades kept", static_cast<double>(keptCount));
    // A capture's one cascade clears its own tile, not the atlas the main view clears and draws whole after it; so do
    // the cascades drawn among kept ones.
    const bool clearTile = (m_state.capturing && drawn < count && m_clearTilePipeline) || keptCount > 0;
    auto pass = m_state.context->BeginRenderPass({.depthTarget = m_cascadeShadows.get(),
                                                  .clearDepth = clearTile ? std::nullopt : std::optional(1.0f),
                                                  .depthOnly = true});
    std::array<float, MaxShadowCascades> texelSizes{};
    for (std::uint32_t cascade = 0; cascade < drawn; ++cascade) {
        const ShadowView& view = views[cascade];
        shadows.cascadeViews[cascade] = TileFromClip * view.viewProjection;
        texelSizes[cascade] = view.texelSize;
        if (kept[cascade]) {
            continue;
        }
        const Viewport viewport{.x = static_cast<float>(cascade % columns * size),
                                .y = static_cast<float>(cascade / columns * size),
                                .width = static_cast<float>(size),
                                .height = static_cast<float>(size)};
        if (clearTile) {
            Viewport far = viewport;
            far.minDepth = 1.0f;
            pass.SetViewport(far);
            pass.BindPipeline(*m_clearTilePipeline);
            pass.Draw(3);
        }
        pass.SetViewport(viewport);
        DrawCasters(pass, view.viewProjection, true,
                    GatherCasters(view.viewProjection, true, false, m_order, view.texelSize * MinCasterTexels));
        m_state.DrawSurfaces(pass, SurfacePass::Shadow, view.viewProjection, true, surfaceViews[cascade]);
    }
    shadows.cascadeTexelSizes = {texelSizes[0], texelSizes[1], texelSizes[2], texelSizes[3]};
    return true;
}

void ShadowRenderer::DrawLocalShadows(SelectedLights& lights, ShadowUniforms& shadows) {
    // The lights that matter most to the view get tiles first; a spot light may still fit where a point light does not.
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < lights.lights.size(); ++i) {
        const LightData& light = *lights.lights[i];
        if (light.type != LightType::Directional && light.castsShadows && light.range > 0.0f &&
            IsSphereInView(m_state.viewProjection, light.position, light.range)) {
            order.push_back(i);
        }
    }
    std::ranges::stable_sort(order, {},
                             [&](std::size_t i) { return GetLightRank(*lights.lights[i], m_state.camera.position); });
    std::vector<std::size_t> shadowed;
    std::size_t tileCount = 0;
    for (const std::size_t i : order) {
        const std::size_t tiles = GetTileCount(*lights.lights[i]);
        if (tileCount + tiles <= Renderer3D::MaxShadowTiles) {
            shadowed.push_back(i);
            tileCount += tiles;
        }
    }
    if (shadowed.empty()) {
        return;
    }

    // A probe's capture is drawn before the frame's main view, which draws the tiles again: it takes the ones the last
    // view left, rather than drawing tiles of its own over the whole atlas to have them drawn again right after.
    if (m_state.capturing && ReuseLocalShadows(lights, shadows)) {
        return;
    }
    const std::uint32_t size = m_state.config.localShadowMapSize;
    if (!m_localShadows || m_localShadows->GetWidth() != LocalShadowColumns * size) {
        m_tileContents = {};
        m_localShadows = m_state.device->CreateTexture({.width = LocalShadowColumns * size,
                                                        .height = LocalShadowRows * size,
                                                        .format = TextureFormat::Depth32Float,
                                                        .renderTarget = true});
        if (!m_localShadows) {
            return;
        }
    }
    AssignTiles(lights, shadowed);
    shadows.tileLayout = GetLocalShadowLayout(size);

    // Custom surfaces draw shadows of their own, whose changes Renderer3D can tell only by their revisions; without
    // one, every tile is drawn.
    const std::optional<std::uint64_t> surfaceRevision = GetSurfaceShadowRevision();
    const bool keepable = m_clearTilePipeline && surfaceRevision;
    const std::uint64_t surfaces = surfaceRevision.value_or(0);
    std::array<ShadowView, Renderer3D::MaxShadowTiles> views{};
    std::array<std::uint32_t, Renderer3D::MaxShadowTiles> surfaceViews{};
    std::array<ViewCasters, Renderer3D::MaxShadowTiles> casters{};
    std::array<bool, Renderer3D::MaxShadowTiles> kept{};
    std::size_t keptCount = 0;
    for (const std::size_t i : shadowed) {
        const LightData& light = *lights.lights[i];
        const auto first = static_cast<std::size_t>(lights.shadows[i]);
        // What a point light's six faces see is within its reach, which is quicker to find once than in each face.
        std::span<const std::uint32_t> candidates = m_order;
        if (light.type == LightType::Point) {
            m_lightCasters.clear();
            for (const std::uint32_t index : m_order) {
                const BoundingSphere& bounds = m_state.commands[index].bounds;
                const float reach = bounds.radius + light.range;
                if (LengthSquared(bounds.center - light.position) <= reach * reach) {
                    m_lightCasters.push_back(index);
                }
            }
            candidates = m_lightCasters;
        }
        for (std::size_t face = 0; face < GetTileCount(light); ++face) {
            const std::size_t tile = first + face;
            views[tile] = light.type == LightType::Point
                              ? GetPointShadowView(light, static_cast<std::uint32_t>(face), size)
                              : GetSpotShadowView(light, size);
            casters[tile] = GatherCasters(views[tile].viewProjection, false, keepable, candidates);
            const TileContent& content = m_tileContents[tile];
            kept[tile] = keepable && content.valid && content.viewProjection == views[tile].viewProjection &&
                         content.casters == casters[tile].look && content.surfaces == surfaces;
            keptCount += kept[tile] ? 1 : 0;
            // Surfaces prepare only the views they will draw.
            if (!kept[tile]) {
                surfaceViews[tile] =
                    m_state.PrepareSurfaces(*m_state.context, SurfacePass::Shadow, views[tile].viewProjection, false);
            }
        }
    }
    // With no tile to keep, clearing the whole atlas is quicker than clearing the tiles one by one, and empties the
    // others.
    if (keptCount == 0) {
        m_tileContents = {};
    }
    auto pass = m_state.context->BeginRenderPass({.depthTarget = m_localShadows.get(),
                                                  .clearDepth = keptCount == 0 ? std::optional(1.0f) : std::nullopt,
                                                  .depthOnly = true});
    for (const std::size_t i : shadowed) {
        const LightData& light = *lights.lights[i];
        const auto first = static_cast<std::size_t>(lights.shadows[i]);
        for (std::size_t face = 0; face < GetTileCount(light); ++face) {
            const std::size_t tile = first + face;
            const ShadowView& view = views[tile];
            shadows.tileViews[tile] = TileFromClip * view.viewProjection;
            lights.shadowTexelSizes[i] = view.texelSize;
            if (kept[tile]) {
                continue;
            }
            const Viewport viewport{.x = static_cast<float>(tile % LocalShadowColumns * size),
                                    .y = static_cast<float>(tile / LocalShadowColumns * size),
                                    .width = static_cast<float>(size),
                                    .height = static_cast<float>(size)};
            if (keptCount > 0) {
                // The depth range puts the triangle over the tile at the far plane.
                Viewport far = viewport;
                far.minDepth = 1.0f;
                pass.SetViewport(far);
                pass.BindPipeline(*m_clearTilePipeline);
                pass.Draw(3);
            }
            pass.SetViewport(viewport);
            DrawCasters(pass, view.viewProjection, false, casters[tile]);
            m_state.DrawSurfaces(pass, SurfacePass::Shadow, view.viewProjection, false, surfaceViews[tile]);
            m_tileContents[tile] = {.valid = keepable,
                                    .viewProjection = view.viewProjection,
                                    .casters = casters[tile].look,
                                    .surfaces = surfaces};
        }
    }
    Profiler::Count("Shadow tiles kept", static_cast<double>(keptCount));
}

bool ShadowRenderer::ReuseLocalShadows(SelectedLights& lights, ShadowUniforms& shadows) {
    const std::uint32_t size = m_state.config.localShadowMapSize;
    if (m_lightTiles.empty() || !m_localShadows || m_localShadows->GetWidth() != LocalShadowColumns * size) {
        return false;
    }
    shadows.tileLayout = GetLocalShadowLayout(size);
    for (std::size_t i = 0; i < lights.lights.size(); ++i) {
        const LightData& light = *lights.lights[i];
        if (light.type == LightType::Directional || !light.castsShadows) {
            continue;
        }
        const auto drawn = std::ranges::find_if(
            m_lightTiles, [&](const LightTiles& tiles) { return HaveSameShadowViews(tiles.light, light); });
        if (drawn == m_lightTiles.end()) {
            continue;
        }
        for (std::size_t face = 0; face < GetTileCount(light); ++face) {
            const ShadowView view = light.type == LightType::Point
                                        ? GetPointShadowView(light, static_cast<std::uint32_t>(face), size)
                                        : GetSpotShadowView(light, size);
            shadows.tileViews[drawn->first + face] = TileFromClip * view.viewProjection;
            lights.shadowTexelSizes[i] = view.texelSize;
        }
        lights.shadows[i] = static_cast<float>(drawn->first);
    }
    return true;
}

std::optional<std::uint64_t> ShadowRenderer::GetSurfaceShadowRevision() const {
    ShadowLook look;
    for (const CustomSurface* surface : m_state.surfaces) {
        const std::optional<std::uint64_t> revision = surface->GetShadowRevision();
        if (!revision) {
            return std::nullopt;
        }
        look.Add(surface);
        look.Add(*revision);
    }
    return look.Get();
}

void ShadowRenderer::AssignTiles(SelectedLights& lights, std::span<const std::size_t> shadowed) {
    std::array<bool, Renderer3D::MaxShadowTiles> used{};
    const auto isFree = [&](std::size_t first, std::size_t count) {
        return first + count <= used.size() && std::none_of(used.begin() + static_cast<std::ptrdiff_t>(first),
                                                            used.begin() + static_cast<std::ptrdiff_t>(first + count),
                                                            [](bool taken) { return taken; });
    };
    const auto take = [&](std::size_t i, std::size_t first) {
        std::fill_n(used.begin() + static_cast<std::ptrdiff_t>(first), GetTileCount(*lights.lights[i]), true);
        lights.shadows[i] = static_cast<float>(first);
    };
    for (const std::size_t i : shadowed) {
        const LightData& light = *lights.lights[i];
        const auto previous = std::ranges::find_if(
            m_lightTiles, [&](const LightTiles& tiles) { return HaveSameShadowViews(tiles.light, light); });
        if (previous != m_lightTiles.end() && isFree(previous->first, GetTileCount(light))) {
            take(i, previous->first);
        }
    }
    bool fitted = true;
    for (const std::size_t i : shadowed) {
        if (lights.shadows[i] >= 0.0f) {
            continue;
        }
        std::size_t first = 0;
        while (first < used.size() && !isFree(first, GetTileCount(*lights.lights[i]))) {
            ++first;
        }
        if (first == used.size()) {
            fitted = false;
            break;
        }
        take(i, first);
    }
    // The tiles lights keep can leave gaps too small for a point light's six; the lights then go side by side again.
    if (!fitted) {
        std::size_t next = 0;
        for (const std::size_t i : shadowed) {
            lights.shadows[i] = static_cast<float>(next);
            next += GetTileCount(*lights.lights[i]);
        }
    }
    m_lightTiles.clear();
    for (const std::size_t i : shadowed) {
        m_lightTiles.push_back({*lights.lights[i], static_cast<std::size_t>(lights.shadows[i])});
    }
}

bool ShadowRenderer::DrawSkyOcclusion(ShadowUniforms& shadows) {
    const std::uint32_t size = m_state.config.skyOcclusionSize;
    if (!m_skyOcclusion || m_skyOcclusion->GetWidth() != size) {
        m_skyContent = {};
        m_skyOcclusion = m_state.device->CreateTexture(
            {.width = size, .height = size, .format = TextureFormat::Depth32Float, .renderTarget = true});
        if (!m_skyOcclusion) {
            return false;
        }
    }
    const float distance =
        std::max(m_state.capturing ? std::min(m_state.config.skyOcclusionDistance, m_state.camera.farPlane)
                                   : m_state.config.skyOcclusionDistance,
                 1.0f);
    // The main view's map serves for SkyOcclusionInterval frames, and captures of what lies well inside it, while
    // the camera has moved less than an eighth of its reach; what moves under it shows a few frames late.
    const Vector3 position = m_state.camera.position;
    const auto movedWithin = [&](float share) {
        const Vector2 moved{position.x - m_skyContent.center.x, position.z - m_skyContent.center.z};
        return LengthSquared(moved) < share * share * m_skyContent.distance * m_skyContent.distance;
    };
    const bool usable = m_skyContent.valid && m_skyContent.size == size;
    const bool keep = m_state.capturing ? usable && movedWithin(0.5f)
                                        : usable && m_skyContent.distance == distance &&
                                              m_skyContent.age < SkyOcclusionInterval && movedWithin(0.125f);
    if (keep) {
        if (!m_state.capturing) {
            ++m_skyContent.age;
        }
        shadows.skyOcclusionView = m_skyContent.view;
        shadows.skyOcclusionParams = m_skyContent.params;
        return true;
    }
    const ShadowView view = GetSkyOcclusionView(position, distance, size);
    // What is above the view still covers what is under it, as its depth is clamped to the top.
    const std::uint32_t surfaceView =
        m_state.PrepareSurfaces(*m_state.context, SurfacePass::Shadow, view.viewProjection, true);
    auto pass =
        m_state.context->BeginRenderPass({.depthTarget = m_skyOcclusion.get(), .clearDepth = 1.0f, .depthOnly = true});
    DrawCasters(pass, view.viewProjection, true,
                GatherCasters(view.viewProjection, true, false, m_order, view.texelSize * MinCasterTexels));
    m_state.DrawSurfaces(pass, SurfacePass::Shadow, view.viewProjection, true, surfaceView);
    shadows.skyOcclusionView = TileFromClip * view.viewProjection;
    // Cover is looked for over a couple of meters, enough to see past the edge of a roof, and a few texels at least.
    shadows.skyOcclusionParams = {1.0f, std::max(2.0f, 4.0f * view.texelSize), 1.0f / (2.0f * distance),
                                  view.texelSize};
    // A capture's map, of its own small reach, replaces the main view's, which the next main view then draws again.
    m_skyContent = {.valid = !m_state.capturing,
                    .center = position,
                    .distance = distance,
                    .size = size,
                    .age = 0,
                    .view = shadows.skyOcclusionView,
                    .params = shadows.skyOcclusionParams};
    return true;
}

void ShadowRenderer::BindCutout(RenderPass& pass, const DrawCommand& command, const Texture*& boundTexture,
                                const Sampler*& boundSampler) const {
    // Cutout shadows follow the mesh's UVs, even for textures projected from world space.
    const Texture* texture = command.textures[0] ? command.textures[0] : m_state.whiteTexture.get();
    const Sampler* sampler = command.nearestFiltering ? m_state.nearestSampler.get() : m_state.sampler.get();
    if (texture != boundTexture || sampler != boundSampler) {
        pass.BindFragmentTexture(0, *texture, *sampler);
        boundTexture = texture;
        boundSampler = sampler;
    }
    pass.PushFragmentUniforms(0, Vector4{command.color.a, command.alphaCutoff, 0.0f, 0.0f});
}

ShadowRenderer::ViewCasters ShadowRenderer::GatherCasters(const Matrix4& viewProjection, bool ignoreNear, bool withLook,
                                                          std::span<const std::uint32_t> candidates, float minRadius) {
    SPOT_PROFILE_SCOPE("Renderer3D::GatherShadowCasters");
    // The view's casters, gathered so those that cast the same shadow are side by side, whatever the view leaves out
    // between them, and read through their indices. Transparent surfaces let light through, so they cast no shadow.
    // The view's casters go after those of the views drawn before, in one list that DrawShadows() uploads once.
    ViewCasters view{.start = m_frameCasters.size(), .firstRun = m_worldRuns.size()};
    const Frustum frustum(viewProjection, ignoreNear);
    std::uint64_t look = 0;
    bool worldCasters = false;
    for (const std::uint32_t index : candidates) {
        const DrawCommand& command = m_state.commands[index];
        if (!frustum.Contains(command.bounds.center, command.bounds.radius)) {
            continue;
        }
        if (command.instanceBuffer) {
            worldCasters = true;
            continue;
        }
        if (command.bounds.radius < minRadius) {
            continue;
        }
        m_frameCasters.push_back(index);
        if (withLook) {
            ShadowLook caster;
            caster.AddShape(command);
            caster.Add(&command.transform, sizeof(command.transform));
            if (command.skinCount) {
                caster.Add(m_state.paletteData.data() + command.skinOffset, command.skinCount * sizeof(Matrix4));
            }
            look += caster.Get();
        }
    }
    view.commands = m_frameCasters.size() - view.start;
    // Batches of worlds the view reaches are culled instance by instance into the casters, as those cast into small
    // views, such as a point light's, are mostly out of them.
    const auto worldOrder = worldCasters ? candidates : std::span<const std::uint32_t>();
    for (const std::uint32_t index : worldOrder) {
        const DrawCommand& command = m_state.commands[index];
        if (!command.instanceBuffer || !frustum.Contains(command.bounds.center, command.bounds.radius)) {
            continue;
        }
        const auto first = static_cast<std::uint32_t>(m_frameCasters.size());
        for (std::uint32_t i = command.instanceFirst; i < command.instanceFirst + command.instanceCount; ++i) {
            const InstanceData& instance = command.instanceData[i];
            const Vector4& bounds = instance.bounds;
            if (bounds.w < minRadius || !frustum.Contains({bounds.x, bounds.y, bounds.z}, bounds.w)) {
                continue;
            }
            // The level of detail the camera sees casts the shadow.
            const float minSize = std::bit_cast<float>(instance.skin[2]);
            const float maxSize = std::bit_cast<float>(instance.skin[3]);
            if (minSize > 0.0f || maxSize < std::numeric_limits<float>::infinity()) {
                const float size = GetScreenSize(m_state.camera, {{bounds.x, bounds.y, bounds.z}, bounds.w});
                if (size < minSize || size >= maxSize) {
                    continue;
                }
            }
            m_frameCasters.push_back(i);
            if (withLook) {
                ShadowLook caster;
                caster.AddShape(command);
                caster.Add(static_cast<const void*>(command.instanceBuffer));
                caster.Add(i);
                caster.Add(&instance.model, sizeof(instance.model));
                look += caster.Get();
            }
        }
        const auto count = static_cast<std::uint32_t>(m_frameCasters.size()) - first;
        if (count > 0) {
            m_worldRuns.push_back({index, first, count});
        }
    }
    view.runs = m_worldRuns.size() - view.firstRun;
    view.look = look;
    return view;
}

void ShadowRenderer::DrawCasters(RenderPass& pass, const Matrix4& viewProjection, bool ignoreNear,
                                 const ViewCasters& view) {
    SPOT_PROFILE_SCOPE("Renderer3D::DrawShadowCasters");
    // Pushed even without casters: the custom surfaces drawn after them read the same view.
    pass.PushVertexUniforms(0, MakeFrameUniforms(viewProjection, m_state.camera, m_state.wind, ignoreNear));
    if (view.commands == 0 && view.runs == 0) {
        return;
    }
    pass.BindVertexStorageBuffer(0, *m_state.instances);
    pass.BindVertexStorageBuffer(1, *m_casters);
    const Pipeline* boundPipeline = nullptr;
    const Texture* boundTexture = nullptr;
    const Sampler* boundSampler = nullptr;
    const std::span<const std::uint32_t> casters(m_frameCasters.data() + view.start, view.commands);
    for (std::size_t first = 0; first < casters.size();) {
        const DrawCommand& command = m_state.commands[casters[first]];
        std::size_t end = first + 1;
        while (end < casters.size() && HaveSameShadow(command, m_state.commands[casters[end]])) {
            ++end;
        }
        const Pipeline* pipeline = GetPipeline(command);
        if (pipeline != boundPipeline) {
            pass.BindPipeline(*pipeline);
            boundPipeline = pipeline;
        }
        if (command.alphaMode == AlphaMode::Cutout) {
            BindCutout(pass, command, boundTexture, boundSampler);
        }
        if (command.skinCount) {
            pass.BindVertexStorageBuffer(2, *m_state.palettes);
            pass.BindVertexBuffer(1, *command.mesh->GetSkinBuffer());
        }
        pass.BindVertexBuffer(0, command.mesh->GetVertexBuffer());
        pass.BindIndexBuffer(command.mesh->GetIndexBuffer(), IndexType::UInt32);
        pass.PushVertexUniforms(1, BatchUniforms{{static_cast<std::uint32_t>(view.start + first), 0, 0, 0}});
        pass.DrawIndexed(command.indexCount, static_cast<std::uint32_t>(end - first), command.firstIndex);
        ++m_state.stats.shadowDrawCalls;
        first = end;
    }
    for (const WorldRun& run : std::span(m_worldRuns).subspan(view.firstRun, view.runs)) {
        const DrawCommand& command = m_state.commands[run.command];
        const Pipeline* pipeline = GetPipeline(command);
        if (pipeline != boundPipeline) {
            pass.BindPipeline(*pipeline);
            boundPipeline = pipeline;
        }
        if (command.alphaMode == AlphaMode::Cutout) {
            BindCutout(pass, command, boundTexture, boundSampler);
        }
        pass.BindVertexStorageBuffer(0, *command.instanceBuffer);
        pass.BindVertexBuffer(0, command.mesh->GetVertexBuffer());
        pass.BindIndexBuffer(command.mesh->GetIndexBuffer(), IndexType::UInt32);
        pass.PushVertexUniforms(1, BatchUniforms{{run.first, 0, 0, 0}});
        pass.DrawIndexed(command.indexCount, run.count, command.firstIndex);
        ++m_state.stats.shadowDrawCalls;
    }
}

const Pipeline* ShadowRenderer::GetPipeline(const DrawCommand& command) const {
    if (command.skinCount) {
        const auto variant = (command.alphaMode == AlphaMode::Cutout ? 3u : 0u) + (command.doubleSided ? 2u
                                                                                   : command.mirrored  ? 1u
                                                                                                       : 0u);
        return m_skinnedPipelines[variant].get();
    }
    if (command.alphaMode == AlphaMode::Cutout) {
        return command.doubleSided ? m_doubleSidedCutoutPipeline.get()
               : command.mirrored  ? m_mirroredCutoutPipeline.get()
                                   : m_cutoutPipeline.get();
    }
    return command.doubleSided ? m_doubleSidedPipeline.get()
           : command.mirrored  ? m_mirroredPipeline.get()
                               : m_pipeline.get();
}

} // namespace Spot::Detail
