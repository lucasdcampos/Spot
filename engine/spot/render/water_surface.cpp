#include "spot/render/water_surface.h"

#include "spot/core/debug/log.h"
#include "spot/core/debug/profiler.h"
#include "spot/graphics/buffer.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/pipeline.h"
#include "spot/graphics/render_context.h"
#include "spot/graphics/shader.h"
#include "spot/graphics/texture.h"

#include "fullscreen.vert.h"
#include "water.frag.h"
#include "water.vert.h"
#include "water_underwater.frag.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace Spot {

namespace {

// A vertex of the patch: its cell coordinates.
struct PatchVertex {
    float x;
    float z;
};

// These mirror water.vert.hlsl's and water_common.hlsl's uniforms.
struct VertexUniforms {
    Vector4 rectOrigin;
    Vector4 rectAxes;
    Vector4 levels;
    Vector4 radial;
    std::array<Vector4, WaterWaves::LargeCount> waveA;
    std::array<Vector4, WaterWaves::LargeCount> waveB;
    std::array<Vector4, WaterWaves::LargeCount> waveC;
    std::array<Vector4, WaterWaves::LargeCount> waveD;
};

struct FragmentUniforms {
    Vector4 absorption;
    Vector4 scatter;
    Vector4 settings;
    Vector4 times;
    Vector4 origin;
    Vector4 nearGrid;
    Vector4 wideGrid;
    Vector4 gains;
    Matrix4 viewProjection;
    Matrix4 inverseViewProjection;
    std::array<Vector4, WaterWaves::RippleCount> rippleA;
    std::array<Vector4, WaterWaves::RippleCount> rippleB;
};

// The fragment texture slots of the water's own textures, which water_common.hlsl declares.
constexpr std::uint32_t SceneColorSlot = 0;
constexpr std::uint32_t SceneDepthSlot = 3;
constexpr std::uint32_t NearRipplesSlot = 4;
constexpr std::uint32_t WideRipplesSlot = 5;
constexpr std::uint32_t NoiseSlot = 6;

// The share of each level's range over which its vertices slide to the next level's grid.
constexpr float MorphShare = 0.3f;
constexpr float Far = std::numeric_limits<float>::max();
constexpr std::uint32_t NoiseSize = 256;
// The waves' positions are kept relative to a point on a grid of this many meters, so their phases stay precise.
constexpr float WaveOriginGrid = 128.0f;

bool HaveSameDepth(const DepthState& a, const DepthState& b) {
    return a.format == b.format && a.test == b.test && a.write == b.write && a.compare == b.compare &&
           a.biasConstant == b.biasConstant && a.biasSlope == b.biasSlope && a.clamp == b.clamp;
}

std::uint32_t Hash(std::int32_t x, std::int32_t y, std::uint32_t seed) {
    std::uint32_t h =
        static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

float Hash01(std::int32_t x, std::int32_t y, std::uint32_t seed) {
    return static_cast<float>(Hash(x, y, seed) >> 8) / 16777216.0f;
}

std::int32_t Wrap(std::int32_t value, std::int32_t period) {
    return ((value % period) + period) % period;
}

// Smooth noise over a square that repeats every period lattice cells, from 0 to 1.
float TilingNoise(float x, float y, std::int32_t period, std::uint32_t seed) {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const auto ix = static_cast<std::int32_t>(fx);
    const auto iy = static_cast<std::int32_t>(fy);
    const auto smooth = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const float tx = smooth(x - fx);
    const float ty = smooth(y - fy);
    const auto at = [&](std::int32_t dx, std::int32_t dy) {
        return Hash01(Wrap(ix + dx, period), Wrap(iy + dy, period), seed);
    };
    const float top = at(0, 0) + (at(1, 0) - at(0, 0)) * tx;
    const float bottom = at(0, 1) + (at(1, 1) - at(0, 1)) * tx;
    return top + (bottom - top) * ty;
}

float TilingFractal(float u, float v, std::int32_t period, int octaves, std::uint32_t seed) {
    float sum = 0.0f;
    float weight = 0.5f;
    float total = 0.0f;
    for (int octave = 0; octave < octaves; ++octave) {
        const std::int32_t cells = period << octave;
        sum += weight * TilingNoise(u * static_cast<float>(cells), v * static_cast<float>(cells), cells,
                                    seed + static_cast<std::uint32_t>(octave) * 31u);
        total += weight;
        weight *= 0.5f;
    }
    return sum / total;
}

// How far the nearest of a jittered point in every cell is, in cells, over a square that repeats every period of them.
float TilingCells(float u, float v, std::int32_t period, std::uint32_t seed) {
    const float x = u * static_cast<float>(period);
    const float y = v * static_cast<float>(period);
    const auto ix = static_cast<std::int32_t>(std::floor(x));
    const auto iy = static_cast<std::int32_t>(std::floor(y));
    float nearest = 4.0f;
    for (std::int32_t dy = -1; dy <= 1; ++dy) {
        for (std::int32_t dx = -1; dx <= 1; ++dx) {
            const std::int32_t cx = ix + dx;
            const std::int32_t cy = iy + dy;
            const float px = static_cast<float>(cx) + Hash01(Wrap(cx, period), Wrap(cy, period), seed);
            const float py = static_cast<float>(cy) + Hash01(Wrap(cx, period), Wrap(cy, period), seed + 77u);
            nearest = std::min(nearest, (px - x) * (px - x) + (py - y) * (py - y));
        }
    }
    return std::sqrt(nearest);
}

// Noise that repeats, in four channels water.frag.hlsl reads: smooth, cells (bubbles), ridges (the lines light is
// gathered into) and smooth again.
std::vector<std::uint8_t> MakeNoise() {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(NoiseSize) * NoiseSize * 4);
    const auto toByte = [](float value) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    for (std::uint32_t y = 0; y < NoiseSize; ++y) {
        for (std::uint32_t x = 0; x < NoiseSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(NoiseSize);
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(NoiseSize);
            const float smooth = TilingFractal(u, v, 4, 5, 11u);
            const float bubbles = 1.0f - std::min(TilingCells(u, v, 14, 21u) * 1.15f, 1.0f);
            // Where noise crosses its middle, a line, narrow where it changes fast.
            const float ridgeNoise = TilingFractal(u, v, 6, 4, 33u);
            const float ridge = std::pow(1.0f - std::abs(2.0f * ridgeNoise - 1.0f), 3.0f);
            const float other = TilingFractal(u, v, 5, 5, 57u);
            std::uint8_t* pixel = &pixels[(static_cast<std::size_t>(y) * NoiseSize + x) * 4];
            pixel[0] = toByte((smooth - 0.5f) * 1.7f + 0.5f);
            pixel[1] = toByte(bubbles * bubbles * 1.2f);
            pixel[2] = toByte(ridge);
            pixel[3] = toByte((other - 0.5f) * 1.7f + 0.5f);
        }
    }
    return pixels;
}

} // namespace

struct WaterSurface::Patch {
    // Its first corner in the rectangle's coordinates, and its size along each axis.
    Vector4 node;
    // The distances over which its vertices slide to the next level's grid.
    Vector4 morph;
};

struct WaterSurface::View {
    std::unique_ptr<Buffer> patches;
    std::uint32_t count = 0;
};

struct WaterSurface::CachedPipeline {
    bool underwater;
    std::optional<TextureFormat> colorFormat;
    std::uint32_t sampleCount;
    DepthState depth;
    std::unique_ptr<Pipeline> pipeline;
};

WaterSurface::WaterSurface(WaterDesc desc) : m_desc(std::move(desc)), m_waves(m_desc.look) {
    m_valid =
        m_desc.size.x > 0.0f && m_desc.size.y > 0.0f && std::isfinite(m_desc.size.x) && std::isfinite(m_desc.size.y);
    if (!m_valid) {
        Log::GetEngineLogger().Error("Water needs a size along both its sides");
        return;
    }
    m_desc.cellSize = std::max(m_desc.cellSize, 0.05f);
    m_patchSize = {m_desc.cellSize * PatchCells, m_desc.cellSize * PatchCells};
    m_patchesX = std::max(static_cast<std::uint32_t>(std::ceil(m_desc.size.x / m_patchSize.x)), 1u);
    m_patchesZ = std::max(static_cast<std::uint32_t>(std::ceil(m_desc.size.y / m_patchSize.y)), 1u);
    m_levels = static_cast<std::uint32_t>(std::bit_width(std::bit_ceil(std::max(m_patchesX, m_patchesZ)) - 1)) + 1;
    SetLook(m_desc.look);
}

WaterSurface::~WaterSurface() = default;

void WaterSurface::SetLook(const WaterLook& look) {
    m_desc.look = look;
    m_waves.Configure(look);
    m_waveHeight = 0.0f;
    m_waveReach = 0.0f;
    for (const WaterWave& wave : m_waves.GetLarge()) {
        m_waveHeight += wave.amplitude;
        m_waveReach += wave.choppiness * wave.amplitude;
    }
}

Vector2 WaterSurface::ToRect(Vector2 position) const {
    const Vector2 offset = position - Vector2{m_desc.position.x, m_desc.position.z};
    return {offset.x * m_desc.axisX.x + offset.y * m_desc.axisX.y + m_desc.size.x * 0.5f,
            offset.x * m_desc.axisZ.x + offset.y * m_desc.axisZ.y + m_desc.size.y * 0.5f};
}

Vector2 WaterSurface::FromRect(Vector2 along) const {
    const Vector2 centered = along - m_desc.size * 0.5f;
    return Vector2{m_desc.position.x, m_desc.position.z} + m_desc.axisX * centered.x + m_desc.axisZ * centered.y;
}

bool WaterSurface::Covers(Vector2 position) const {
    const Vector2 along = ToRect(position);
    return along.x >= 0.0f && along.x <= m_desc.size.x && along.y >= 0.0f && along.y <= m_desc.size.y;
}

float WaterSurface::GetHeight(Vector2 position) const {
    if (!Covers(position)) {
        return m_desc.position.y;
    }
    return m_desc.position.y + m_waves.GetHeight(position, m_time);
}

Vector3 WaterSurface::GetNormal(Vector2 position) const {
    Vector2 slope = Covers(position) ? m_waves.GetSlope(position, m_time) : Vector2{};
    if (m_stirring.nearGrid) {
        slope = slope + m_stirring.nearGrid->GetSlope(position) * m_stirring.nearGain;
    }
    return Normalize(Vector3{-slope.x, 1.0f, -slope.y});
}

bool WaterSurface::HasDrawsOverScene(std::uint32_t viewIndex) const {
    return m_valid && viewIndex < m_views.size() && (m_views[viewIndex].count > 0 || m_cameraUnder);
}

bool WaterSurface::CreateResources(GraphicsDevice& device) {
    m_vertexShader = device.CreateShader(Detail::Shaders::WaterVert);
    m_fragmentShader = device.CreateShader(Detail::Shaders::WaterFrag);
    m_fullscreenShader = device.CreateShader(Detail::Shaders::FullscreenVert);
    m_underwaterShader = device.CreateShader(Detail::Shaders::WaterUnderwaterFrag);
    m_repeating = device.CreateSampler({.addressMode = TextureAddressMode::Repeat, .maxAnisotropy = 4.0f});
    m_clamped = device.CreateSampler();
    m_exact = device.CreateSampler({.filter = TextureFilter::Nearest});

    constexpr std::uint32_t Side = PatchCells + 1;
    std::vector<PatchVertex> vertices;
    vertices.reserve(Side * Side);
    for (std::uint32_t z = 0; z < Side; ++z) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            vertices.push_back({static_cast<float>(x), static_cast<float>(z)});
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(PatchCells * PatchCells * 6);
    const auto at = [](std::uint32_t x, std::uint32_t z) { return z * Side + x; };
    for (std::uint32_t z = 0; z < PatchCells; ++z) {
        for (std::uint32_t x = 0; x < PatchCells; ++x) {
            indices.insert(indices.end(),
                           {at(x, z), at(x, z + 1), at(x + 1, z + 1), at(x, z), at(x + 1, z + 1), at(x + 1, z)});
        }
    }
    m_vertices = device.CreateBuffer(BufferUsage::Vertex, vertices);
    m_indices = device.CreateBuffer(BufferUsage::Index, indices);
    m_indexCount = static_cast<std::uint32_t>(indices.size());

    m_noise = device.CreateTexture({.width = NoiseSize, .height = NoiseSize, .mipmaps = true});
    if (m_noise) {
        device.UploadToTexture(*m_noise, MakeNoise());
    }
    // What the ripple grids' slots hold until they have ripples: nothing, which reads as calm.
    m_empty = device.CreateTexture({.width = 1, .height = 1, .format = TextureFormat::Rgba16Float});
    if (m_empty) {
        device.UploadToTexture(*m_empty, std::array<std::uint16_t, 4>{});
    }
    const bool created = m_vertexShader && m_fragmentShader && m_fullscreenShader && m_underwaterShader &&
                         m_repeating && m_clamped && m_exact && m_vertices && m_indices && m_noise && m_empty;
    if (!created) {
        Log::GetEngineLogger().Error("The water's GPU resources could not be created");
        m_valid = false;
    }
    return created;
}

void WaterSurface::UploadRipples(GraphicsDevice& device, const std::shared_ptr<WaterRipples>& grid,
                                 std::unique_ptr<Texture>& texture) {
    if (!grid) {
        texture.reset();
        return;
    }
    const std::uint32_t resolution = grid->GetResolution();
    bool fresh = false;
    if (!texture || texture->GetWidth() != resolution) {
        texture =
            device.CreateTexture({.width = resolution, .height = resolution, .format = TextureFormat::Rgba16Float});
        fresh = true;
    }
    if (texture && (grid->TakeChanged() || fresh)) {
        device.UploadToTexture(*texture, grid->GetPixels());
    }
}

void WaterSurface::SelectNode(const SurfacePrepareContext& context, std::uint32_t level, std::uint32_t x,
                              std::uint32_t z, std::vector<Patch>& patches) const {
    if (x >= m_patchesX || z >= m_patchesZ) {
        return;
    }
    const std::uint32_t span = 1u << level;
    const Vector2 low{static_cast<float>(x) * m_patchSize.x, static_cast<float>(z) * m_patchSize.y};
    const Vector2 high{std::min(low.x + static_cast<float>(span) * m_patchSize.x, m_desc.size.x),
                       std::min(low.y + static_cast<float>(span) * m_patchSize.y, m_desc.size.y)};
    // The patch's box in the world: its corners, and the waves' height and reach around them.
    Vector3 boxLow{std::numeric_limits<float>::max(), m_desc.position.y - m_waveHeight,
                   std::numeric_limits<float>::max()};
    Vector3 boxHigh{-std::numeric_limits<float>::max(), m_desc.position.y + m_waveHeight,
                    -std::numeric_limits<float>::max()};
    for (const Vector2 corner :
         {Vector2{low.x, low.y}, Vector2{high.x, low.y}, Vector2{low.x, high.y}, Vector2{high.x, high.y}}) {
        const Vector2 world = FromRect(corner);
        boxLow.x = std::min(boxLow.x, world.x - m_waveReach);
        boxLow.z = std::min(boxLow.z, world.y - m_waveReach);
        boxHigh.x = std::max(boxHigh.x, world.x + m_waveReach);
        boxHigh.z = std::max(boxHigh.z, world.y + m_waveReach);
    }
    for (const Vector4& plane : context.planes) {
        const Vector3 farthest{plane.x >= 0.0f ? boxHigh.x : boxLow.x, plane.y >= 0.0f ? boxHigh.y : boxLow.y,
                               plane.z >= 0.0f ? boxHigh.z : boxLow.z};
        if (plane.x * farthest.x + plane.y * farthest.y + plane.z * farthest.z + plane.w < 0.0f) {
            return;
        }
    }
    const Vector3 camera = context.camera.position;
    const Vector3 nearest{std::clamp(camera.x, boxLow.x, boxHigh.x), std::clamp(camera.y, boxLow.y, boxHigh.y),
                          std::clamp(camera.z, boxLow.z, boxHigh.z)};
    const float distance = Length(camera - nearest);
    const float baseRange = m_desc.detailDistance * std::max(m_patchSize.x, m_patchSize.y);
    const auto range = [&](std::uint32_t of) { return baseRange * static_cast<float>(1u << of); };
    if (level > 0 && distance < range(level - 1)) {
        const std::uint32_t half = span / 2;
        SelectNode(context, level - 1, x, z, patches);
        SelectNode(context, level - 1, x + half, z, patches);
        SelectNode(context, level - 1, x, z + half, patches);
        SelectNode(context, level - 1, x + half, z + half, patches);
        return;
    }
    const bool top = level + 1 >= m_levels;
    const float end = top ? Far : range(level);
    patches.push_back(
        {{low.x, low.y, static_cast<float>(span) * m_patchSize.x, static_cast<float>(span) * m_patchSize.y},
         {top ? Far : end * (1.0f - MorphShare), end, 0.0f, 0.0f}});
}

void WaterSurface::Prepare(const SurfacePrepareContext& context) {
    if (m_device != &context.device) {
        m_device = &context.device;
        m_vertices.reset();
        m_noise.reset();
        m_nearTexture.reset();
        m_wideTexture.reset();
        m_views.clear();
        m_pipelines.clear();
    }
    if (m_views.size() <= context.viewIndex) {
        m_views.resize(static_cast<std::size_t>(context.viewIndex) + 1);
    }
    View& view = m_views[context.viewIndex];
    view.count = 0;
    if (!m_valid || context.kind != SurfacePass::Lit || !context.mainView) {
        return;
    }
    if (!m_vertices && !CreateResources(context.device)) {
        return;
    }
    SPOT_PROFILE_SCOPE("WaterSurface::Prepare");
    UploadRipples(context.device, m_stirring.nearGrid, m_nearTexture);
    UploadRipples(context.device, m_stirring.wideGrid, m_wideTexture);

    const Vector3 camera = context.camera.position;
    const Vector2 cameraAt{camera.x, camera.z};
    m_cameraUnder = Covers(cameraAt) && camera.y < GetHeight(cameraAt);
    m_waveOrigin = {std::round(camera.x / WaveOriginGrid) * WaveOriginGrid,
                    std::round(camera.z / WaveOriginGrid) * WaveOriginGrid};

    std::vector<Patch> patches;
    patches.reserve(128);
    SelectNode(context, m_levels - 1, 0, 0, patches);
    m_lastPatches = static_cast<std::uint32_t>(patches.size());
    Profiler::Count("Water patches", static_cast<double>(patches.size()));
    if (patches.empty()) {
        return;
    }
    const auto bytes = static_cast<std::uint32_t>(patches.size() * sizeof(Patch));
    if (!view.patches || view.patches->GetSize() < bytes) {
        view.patches = context.device.CreateBuffer({.usage = BufferUsage::Vertex, .size = std::bit_ceil(bytes)});
        if (!view.patches) {
            return;
        }
    }
    context.device.UploadToBuffer(*view.patches, patches, 0, UploadMode::Discard);
    view.count = static_cast<std::uint32_t>(patches.size());
}

const Pipeline* WaterSurface::GetPipeline(const SurfaceDrawContext& context, bool underwater) {
    DepthState depth = context.depth;
    // It draws over what is opaque, so what is level with it shows it, and what it covers is hidden from what comes
    // after it. The view from under the surface changes the whole view before the surface is drawn, without depth.
    depth.test = !underwater;
    depth.write = !underwater;
    depth.compare = CompareOp::LessOrEqual;
    for (const CachedPipeline& cached : m_pipelines) {
        if (cached.underwater == underwater && cached.colorFormat == context.colorFormat &&
            cached.sampleCount == context.sampleCount && HaveSameDepth(cached.depth, depth)) {
            return cached.pipeline.get();
        }
    }
    std::unique_ptr<Pipeline> pipeline;
    if (underwater) {
        pipeline = context.device.CreatePipeline({.vertexShader = m_fullscreenShader.get(),
                                                  .fragmentShader = m_underwaterShader.get(),
                                                  .cullMode = CullMode::None,
                                                  .targetFormat = context.colorFormat,
                                                  .depth = depth,
                                                  .sampleCount = context.sampleCount});
    } else {
        pipeline = context.device.CreatePipeline(
            {.vertexShader = m_vertexShader.get(),
             .fragmentShader = m_fragmentShader.get(),
             .vertexBuffers =
                 {{.stride = sizeof(PatchVertex),
                   .attributes = {{.location = 0, .format = VertexFormat::Float2, .offset = 0}}},
                  {.stride = sizeof(Patch),
                   .attributes = {{.location = 1, .format = VertexFormat::Float4, .offset = 0},
                                  {.location = 2, .format = VertexFormat::Float4, .offset = sizeof(Vector4)}},
                   .inputRate = VertexInputRate::Instance}},
             .cullMode = CullMode::None,
             .targetFormat = context.colorFormat,
             .depth = depth,
             .sampleCount = context.sampleCount});
    }
    if (!pipeline) {
        Log::GetEngineLogger().Error("The water's pipeline could not be created");
        return nullptr;
    }
    m_pipelines.push_back({underwater, context.colorFormat, context.sampleCount, depth, std::move(pipeline)});
    return m_pipelines.back().pipeline.get();
}

void WaterSurface::DrawLit(const SurfaceDrawContext& context) {
    if (!m_valid || !m_vertices || !context.sceneColor || !context.sceneDepth || context.viewIndex >= m_views.size()) {
        return;
    }
    const View& view = m_views[context.viewIndex];
    if ((view.count == 0 || !view.patches) && !m_cameraUnder) {
        return;
    }
    const WaterLook& look = m_desc.look;
    auto& pass = context.pass;

    std::array<float, WaterWaves::LargeCount> largePhases;
    std::array<float, WaterWaves::RippleCount> ripplePhases;
    std::array<Vector2, WaterWaves::LargeCount> groupPhases;
    m_waves.GetPhases(m_waveOrigin, m_time, largePhases, ripplePhases, &groupPhases);
    VertexUniforms vertexUniforms{};
    const Vector2 corner = FromRect({0.0f, 0.0f});
    vertexUniforms.rectOrigin = {corner.x, corner.y, m_desc.size.x, m_desc.size.y};
    vertexUniforms.rectAxes = {m_desc.axisX.x, m_desc.axisX.y, m_desc.axisZ.x, m_desc.axisZ.y};
    vertexUniforms.levels = {m_desc.position.y, static_cast<float>(PatchCells), m_waveOrigin.x, m_waveOrigin.y};
    vertexUniforms.radial = {look.waveCenter.x, look.waveCenter.y, std::max(look.waveStretch, 0.1f),
                             look.waveConvergence > 0.5f ? 1.0f : 0.0f};
    FragmentUniforms fragmentUniforms{};
    const auto& large = m_waves.GetLarge();
    for (std::uint32_t i = 0; i < WaterWaves::LargeCount; ++i) {
        vertexUniforms.waveA[i] = {large[i].direction.x, large[i].direction.y, large[i].wavenumber, large[i].amplitude};
        vertexUniforms.waveB[i] = {largePhases[i], large[i].choppiness, groupPhases[i].x, groupPhases[i].y};
        vertexUniforms.waveC[i] = {large[i].patchA.x, large[i].patchA.y, large[i].patchB.x, large[i].patchB.y};
        vertexUniforms.waveD[i] = {large[i].meanderA, large[i].meanderB, 0.0f, 0.0f};
    }
    const auto& ripples = m_waves.GetRipples();
    for (std::uint32_t i = 0; i < WaterWaves::RippleCount; ++i) {
        fragmentUniforms.rippleA[i] = {ripples[i].direction.x, ripples[i].direction.y, ripples[i].wavenumber,
                                       ripples[i].amplitude};
        fragmentUniforms.rippleB[i] = {ripplePhases[i], 0.0f, 0.0f, 0.0f};
    }
    const float wind = look.windDirection * (3.14159265f / 180.0f);
    const auto grid = [](const std::shared_ptr<WaterRipples>& ripplesGrid, const std::unique_ptr<Texture>& texture) {
        if (!ripplesGrid || !texture || !ripplesGrid->IsActive()) {
            return Vector4{};
        }
        const Vector2 center = ripplesGrid->GetCenter();
        return Vector4{center.x, center.y, 1.0f / ripplesGrid->GetExtent(), 1.0f};
    };
    fragmentUniforms.absorption = {look.absorption.r, look.absorption.g, look.absorption.b,
                                   std::max(look.murkiness, 0.0f)};
    fragmentUniforms.scatter = {look.scatterColor.r, look.scatterColor.g, look.scatterColor.b,
                                std::max(look.refraction, 0.0f)};
    fragmentUniforms.settings = {look.foam, look.shoreFoam, std::max(look.caustics, 0.0f),
                                 std::max(look.edgeSoftness, 0.01f)};
    fragmentUniforms.times = {static_cast<float>(std::fmod(m_time, 16384.0)), 1.0f, m_desc.position.y,
                              m_cameraUnder ? 1.0f : 0.0f};
    fragmentUniforms.origin = {m_waveOrigin.x, m_waveOrigin.y, std::cos(wind), std::sin(wind)};
    fragmentUniforms.nearGrid = grid(m_stirring.nearGrid, m_nearTexture);
    fragmentUniforms.wideGrid = grid(m_stirring.wideGrid, m_wideTexture);
    fragmentUniforms.gains = {m_stirring.nearGain, m_stirring.wideGain, m_stirring.foamGain, look.waveHeight};
    fragmentUniforms.viewProjection = context.viewProjection;
    fragmentUniforms.inverseViewProjection = Inverse(context.viewProjection);

    // What both of its passes read.
    const auto bindTextures = [&] {
        pass.BindFragmentTexture(SceneColorSlot, *context.sceneColor, *m_clamped);
        pass.BindFragmentTexture(SceneDepthSlot, *context.sceneDepth, *m_exact);
        pass.BindFragmentTexture(NearRipplesSlot, m_nearTexture ? *m_nearTexture : *m_empty, *m_repeating);
        pass.BindFragmentTexture(WideRipplesSlot, m_wideTexture ? *m_wideTexture : *m_empty, *m_repeating);
        pass.BindFragmentTexture(NoiseSlot, *m_noise, *m_repeating);
    };
    pass.PushFragmentUniforms(1, fragmentUniforms);

    if (m_cameraUnder) {
        if (const Pipeline* underwater = GetPipeline(context, true)) {
            pass.BindPipeline(*underwater);
            bindTextures();
            pass.Draw(3);
        }
    }
    if (view.count == 0 || !view.patches) {
        return;
    }
    const Pipeline* pipeline = GetPipeline(context, false);
    if (!pipeline) {
        return;
    }
    pass.BindPipeline(*pipeline);
    pass.PushVertexUniforms(1, vertexUniforms);
    bindTextures();
    pass.BindVertexBuffer(0, *m_vertices);
    pass.BindVertexBuffer(1, *view.patches);
    pass.BindIndexBuffer(*m_indices, IndexType::UInt32);
    pass.DrawIndexed(m_indexCount, view.count);
}

} // namespace Spot
