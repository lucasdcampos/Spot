#include "spot/render/terrain_surface.h"

#include "spot/core/debug/log.h"
#include "spot/core/debug/profiler.h"
#include "spot/core/math/noise.h"
#include "spot/graphics/buffer.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/pipeline.h"
#include "spot/graphics/render_context.h"
#include "spot/graphics/shader.h"
#include "spot/graphics/texture.h"

#include "shadow.frag.h"
#include "terrain.frag.h"
#include "terrain.vert.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace Spot {

namespace {

// A vertex of the patch: its cell coordinates, and 1 for those that hang below the edge as a skirt.
struct PatchVertex {
    float x;
    float z;
    float skirt;
};

// These mirror terrain.vert.hlsl's and terrain.frag.hlsl's uniforms.
struct TerrainUniforms {
    // The first sample's X and Z, then the heightmap's columns and rows.
    Vector4 placement;
    // The size of a cell along X and Z, then the cells of a patch along each side.
    Vector4 grid;
    // The camera levels of detail follow, in xyz.
    Vector4 lodCamera;
};

struct LookUniforms {
    // The first sample's X and Z, and one over the terrain's size along each.
    Vector4 mapPlace;
    // Per layer: one over its tile size, its normal scale and roughness.
    Vector4 layer0;
    Vector4 layer1;
    Vector4 layer2;
    Color tint0;
    Color tint1;
    Color tint2;
    // The degrees from which the second layer covers and past which it covers wholly, the height under which the
    // third covers, and one over the meters it takes to cover wholly.
    Vector4 rules;
    // How sharply layers meet, and how much the ground's brightness drifts.
    Vector4 blend;
    // The first layer's dry color, and its bare ground's.
    Color dryColor;
    Color bareColor;
};

// The fragment texture slot of the third layer's color, which terrain.frag.hlsl declares.
constexpr std::uint32_t LowLayerSlot = 15;

// The share of each level's range over which its vertices slide to the next level's grid.
constexpr float MorphShare = 0.3f;
constexpr float Far = std::numeric_limits<float>::max();

float Smoothstep01(float from, float to, float value) {
    const float t = std::clamp((value - from) / std::max(to - from, 1e-4f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

bool HaveSameDepth(const DepthState& a, const DepthState& b) {
    return a.format == b.format && a.test == b.test && a.write == b.write && a.compare == b.compare &&
           a.biasConstant == b.biasConstant && a.biasSlope == b.biasSlope && a.clamp == b.clamp;
}

} // namespace

struct TerrainSurface::Patch {
    // Its first corner's X and Z, and its size along each.
    Vector4 node;
    // The distances over which its vertices slide to the next level's grid, and how far its skirts hang.
    Vector4 morph;
};

struct TerrainSurface::View {
    std::unique_ptr<Buffer> patches;
    std::uint32_t count = 0;
};

struct TerrainSurface::CachedPipeline {
    SurfacePass kind;
    std::optional<TextureFormat> colorFormat;
    std::uint32_t sampleCount;
    DepthState depth;
    std::unique_ptr<Pipeline> pipeline;
};

TerrainSurface::TerrainSurface(TerrainDesc desc) : m_desc(std::move(desc)) {
    const Heightmap* heights = m_desc.heightmap.get();
    m_valid = heights && heights->IsValid() && m_desc.size.x > 0.0f && m_desc.size.z > 0.0f;
    if (!m_valid) {
        Log::GetEngineLogger().Error("A terrain needs a valid heightmap and a size along X and Z");
        return;
    }
    m_patchesX = (heights->columns - 2) / PatchCells + 1;
    m_patchesZ = (heights->rows - 2) / PatchCells + 1;
    m_levels = static_cast<std::uint32_t>(std::bit_width(std::bit_ceil(std::max(m_patchesX, m_patchesZ)) - 1)) + 1;
    m_patchSize = {m_desc.size.x / static_cast<float>(heights->columns - 1) * PatchCells,
                   m_desc.size.z / static_cast<float>(heights->rows - 1) * PatchCells};

    // Each patch's lowest and highest samples, edges included, then each level's from the four below it.
    m_heightRanges.resize(m_levels);
    m_heightRanges[0].resize(static_cast<std::size_t>(m_patchesX) * m_patchesZ);
    for (std::uint32_t pz = 0; pz < m_patchesZ; ++pz) {
        for (std::uint32_t px = 0; px < m_patchesX; ++px) {
            float low = 1.0f;
            float high = 0.0f;
            for (std::uint32_t z = pz * PatchCells; z <= std::min((pz + 1) * PatchCells, heights->rows - 1); ++z) {
                for (std::uint32_t x = px * PatchCells; x <= std::min((px + 1) * PatchCells, heights->columns - 1);
                     ++x) {
                    const float sample = heights->GetSample(x, z);
                    low = std::min(low, sample);
                    high = std::max(high, sample);
                }
            }
            m_heightRanges[0][pz * m_patchesX + px] = {m_desc.position.y + low * m_desc.size.y,
                                                       m_desc.position.y + high * m_desc.size.y};
        }
    }
    for (std::uint32_t level = 1; level < m_levels; ++level) {
        const std::uint32_t width = (m_patchesX + (1u << level) - 1) >> level;
        const std::uint32_t depth = (m_patchesZ + (1u << level) - 1) >> level;
        const std::uint32_t below = (m_patchesX + (1u << (level - 1)) - 1) >> (level - 1);
        const std::uint32_t belowDepth = (m_patchesZ + (1u << (level - 1)) - 1) >> (level - 1);
        m_heightRanges[level].assign(static_cast<std::size_t>(width) * depth, {Far, -Far});
        for (std::uint32_t z = 0; z < belowDepth; ++z) {
            for (std::uint32_t x = 0; x < below; ++x) {
                const Vector2 child = m_heightRanges[level - 1][z * below + x];
                Vector2& range = m_heightRanges[level][(z / 2) * width + x / 2];
                range = {std::min(range.x, child.x), std::max(range.y, child.y)};
            }
        }
    }
}

TerrainSurface::~TerrainSurface() = default;

void TerrainSurface::SetLook(const TerrainLook& look) {
    if (look == m_desc.look) {
        return;
    }
    // Only the patches are in the map; the layers' rules are worked out at every pixel.
    const bool patches = !look.variation.HasSamePatches(m_desc.look.variation);
    m_desc.look = look;
    m_mapDirty = m_mapDirty || patches;
}

Vector2 TerrainSurface::ToGrid(Vector2 position) const {
    return {(position.x - m_desc.position.x) / m_desc.size.x, (position.y - m_desc.position.z) / m_desc.size.z};
}

float TerrainSurface::GetHeight(Vector2 position) const {
    if (!m_valid) {
        return m_desc.position.y;
    }
    return m_desc.position.y + m_desc.heightmap->Sample(ToGrid(position)) * m_desc.size.y;
}

Vector3 TerrainSurface::GetNormal(Vector2 position) const {
    if (!m_valid) {
        return {0.0f, 1.0f, 0.0f};
    }
    return m_desc.heightmap->SampleNormal(ToGrid(position), {m_desc.size.x, m_desc.size.z}, m_desc.size.y);
}

std::optional<std::uint64_t> TerrainSurface::GetShadowRevision() const {
    return m_desc.castsShadows ? std::optional(m_revision) : std::optional<std::uint64_t>(0);
}

bool TerrainSurface::CreateResources(GraphicsDevice& device) {
    m_vertexShader = device.CreateShader(Detail::Shaders::TerrainVert);
    m_fragmentShader = device.CreateShader(Detail::Shaders::TerrainFrag);
    m_depthShader = device.CreateShader(Detail::Shaders::ShadowFrag);
    m_repeating = device.CreateSampler({.addressMode = TextureAddressMode::Repeat, .maxAnisotropy = 16.0f});
    m_clamped = device.CreateSampler({.maxAnisotropy = 8.0f});

    const Heightmap& heightmap = *m_desc.heightmap;
    std::vector<float> heights(heightmap.samples.size());
    for (std::size_t i = 0; i < heights.size(); ++i) {
        heights[i] = m_desc.position.y + static_cast<float>(heightmap.samples[i]) / 65535.0f * m_desc.size.y;
    }
    m_heights = device.CreateBuffer(BufferUsage::Storage, heights);

    // The grid, then a skirt along each of its four edges, from the first corner along X, then along Z.
    constexpr std::uint32_t Side = PatchCells + 1;
    std::vector<PatchVertex> vertices;
    vertices.reserve(Side * Side + 4 * Side);
    for (std::uint32_t z = 0; z < Side; ++z) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            vertices.push_back({static_cast<float>(x), static_cast<float>(z), 0.0f});
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(PatchCells * PatchCells * 6 + 4 * PatchCells * 6);
    const auto at = [](std::uint32_t x, std::uint32_t z) { return z * Side + x; };
    // Split from each cell's first corner to the opposite one, as the heightmap and physics split it.
    for (std::uint32_t z = 0; z < PatchCells; ++z) {
        for (std::uint32_t x = 0; x < PatchCells; ++x) {
            indices.insert(indices.end(),
                           {at(x, z), at(x, z + 1), at(x + 1, z + 1), at(x, z), at(x + 1, z + 1), at(x + 1, z)});
        }
    }
    const auto addSkirt = [&](auto edge) {
        const auto first = static_cast<std::uint32_t>(vertices.size());
        for (std::uint32_t i = 0; i < Side; ++i) {
            const std::uint32_t top = edge(i);
            vertices.push_back({vertices[top].x, vertices[top].z, 1.0f});
        }
        for (std::uint32_t i = 0; i < PatchCells; ++i) {
            indices.insert(indices.end(), {edge(i), first + i, first + i + 1, edge(i), first + i + 1, edge(i + 1)});
        }
    };
    addSkirt([&](std::uint32_t i) { return at(i, 0); });
    addSkirt([&](std::uint32_t i) { return at(i, PatchCells); });
    addSkirt([&](std::uint32_t i) { return at(0, i); });
    addSkirt([&](std::uint32_t i) { return at(PatchCells, i); });
    m_vertices = device.CreateBuffer(BufferUsage::Vertex, vertices);
    m_indices = device.CreateBuffer(BufferUsage::Index, indices);
    m_indexCount = static_cast<std::uint32_t>(indices.size());

    m_map = device.CreateTexture({.width = heightmap.columns, .height = heightmap.rows, .mipmaps = true});
    m_white = device.CreateTexture({.width = 1, .height = 1});
    if (m_white) {
        device.UploadToTexture(*m_white, std::array<std::uint8_t, 4>{255, 255, 255, 255});
    }
    const bool created = m_vertexShader && m_fragmentShader && m_depthShader && m_repeating && m_clamped && m_heights &&
                         m_vertices && m_indices && m_map && m_white;
    if (!created) {
        Log::GetEngineLogger().Error("The terrain's GPU resources could not be created");
        m_valid = false;
    }
    return created;
}

Vector2 TerrainLook::GetCover(Vector3 normal, float height) const {
    const float slope = std::acos(std::clamp(normal.y, -1.0f, 1.0f)) * 57.2957795f;
    return {Smoothstep01(slopeStart, slopeEnd, slope),
            std::clamp((lowHeight - height) / std::max(lowBlend, 1e-3f), 0.0f, 1.0f)};
}

Vector2 TerrainVariation::Sample(Vector2 position) const {
    if (dryness <= 0.0f && bareness <= 0.0f) {
        return {};
    }
    const float scale = 1.0f / std::max(patchSize, 1.0f);
    const float x = position.x * scale;
    const float z = position.y * scale;
    // Bending the coordinates by more noise turns its blobs into irregular, wandering shapes.
    const float bentX = x + 1.1f * (GetFractalNoise(x * 0.6f, z * 0.6f, 2, seed * 16u + 1u) - 0.5f);
    const float bentZ = z + 1.1f * (GetFractalNoise(x * 0.6f + 31.7f, z * 0.6f - 11.3f, 2, seed * 16u + 2u) - 0.5f);
    // Each covers its share of the ground, with wide soft edges, so patches fade rather than end along a line; dry
    // ground fades in over the widest, as grass dries little by little.
    const auto share = [](float amount, float noise, float softness) {
        return GetNoiseCover(noise, 3, amount, softness);
    };
    const float bare =
        share(bareness, GetFractalNoise(bentX, bentZ, 3, seed * 16u + 3u), 0.08f) *
        std::clamp(0.2f + 0.65f * GetFractalNoise(x * 2.3f, z * 2.3f - 19.9f, 3, seed * 16u + 4u), 0.0f, 1.0f);
    const float dry = share(dryness, GetFractalNoise(bentZ * 1.1f - 7.7f, bentX * 1.1f, 3, seed * 16u + 5u), 0.15f);
    // Bare ground is dry around its edges.
    return {dryness > 0.0f ? std::max(dry, bare * 0.6f) : 0.0f, bare};
}

bool TerrainVariation::HasSamePatches(const TerrainVariation& other) const {
    return patchSize == other.patchSize && dryness == other.dryness && bareness == other.bareness && seed == other.seed;
}

std::size_t TerrainLook::GetLayerAt(Vector3 normal, float height) const {
    // The shares terrain.frag.hlsl gives each layer.
    const Vector2 cover = GetCover(normal, height);
    const float steep = cover.x;
    const float low = cover.y * (1.0f - steep);
    const float base = 1.0f - steep - low;
    return steep >= base && steep >= low ? 1 : low > base ? 2 : 0;
}

void TerrainSurface::UpdateMap(GraphicsDevice& device) {
    SPOT_PROFILE_SCOPE("TerrainSurface::UpdateMap");
    m_mapDirty = false;
    // The normal of the ground at each sample, along X and Z (it always faces up, so Y follows), and how dry and bare
    // the first layer is there, which shaders read across the terrain rather than working them out at every pixel.
    const Heightmap& heightmap = *m_desc.heightmap;
    const TerrainVariation& variation = m_desc.look.variation;
    const Vector2 size{m_desc.size.x, m_desc.size.z};
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(heightmap.columns) * heightmap.rows * 4);
    const auto toByte = [](float value) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    };
    for (std::uint32_t z = 0; z < heightmap.rows; ++z) {
        for (std::uint32_t x = 0; x < heightmap.columns; ++x) {
            const Vector2 at{static_cast<float>(x) / static_cast<float>(heightmap.columns - 1),
                             static_cast<float>(z) / static_cast<float>(heightmap.rows - 1)};
            const Vector3 normal = heightmap.SampleNormal(at, size, m_desc.size.y);
            const Vector2 patches =
                variation.Sample({m_desc.position.x + at.x * size.x, m_desc.position.z + at.y * size.y});
            std::uint8_t* pixel = &pixels[(static_cast<std::size_t>(z) * heightmap.columns + x) * 4];
            pixel[0] = toByte(normal.x * 0.5f + 0.5f);
            pixel[1] = toByte(normal.z * 0.5f + 0.5f);
            pixel[2] = toByte(patches.x);
            pixel[3] = toByte(patches.y);
        }
    }
    device.UploadToTexture(*m_map, pixels);
}

void TerrainSurface::SelectNode(const SurfacePrepareContext& context, std::uint32_t level, std::uint32_t x,
                                std::uint32_t z, std::vector<Patch>& patches) const {
    if (x >= m_patchesX || z >= m_patchesZ) {
        return;
    }
    const std::uint32_t span = 1u << level;
    const bool partial = x + span > m_patchesX || z + span > m_patchesZ;
    const std::uint32_t width = (m_patchesX + span - 1) >> level;
    const Vector2 heights = m_heightRanges[level][(z >> level) * width + (x >> level)];
    const Vector3 low{m_desc.position.x + static_cast<float>(x) * m_patchSize.x, heights.x,
                      m_desc.position.z + static_cast<float>(z) * m_patchSize.y};
    const Vector3 high{std::min(low.x + static_cast<float>(span) * m_patchSize.x, m_desc.position.x + m_desc.size.x),
                       heights.y,
                       std::min(low.z + static_cast<float>(span) * m_patchSize.y, m_desc.position.z + m_desc.size.z)};
    // Out of view when wholly behind any of the view's planes.
    for (const Vector4& plane : context.planes) {
        const Vector3 farthest{plane.x >= 0.0f ? high.x : low.x, plane.y >= 0.0f ? high.y : low.y,
                               plane.z >= 0.0f ? high.z : low.z};
        if (plane.x * farthest.x + plane.y * farthest.y + plane.z * farthest.z + plane.w < 0.0f) {
            return;
        }
    }
    const Vector3 camera = context.camera.position;
    const Vector3 nearest{std::clamp(camera.x, low.x, high.x), std::clamp(camera.y, low.y, high.y),
                          std::clamp(camera.z, low.z, high.z)};
    const float distance = Length(camera - nearest);
    const float baseRange = m_desc.detailDistance * std::max(m_patchSize.x, m_patchSize.y);
    const auto range = [&](std::uint32_t of) { return baseRange * static_cast<float>(1u << of); };
    if (level > 0 && (partial || distance < range(level - 1))) {
        const std::uint32_t half = span / 2;
        SelectNode(context, level - 1, x, z, patches);
        SelectNode(context, level - 1, x + half, z, patches);
        SelectNode(context, level - 1, x, z + half, patches);
        SelectNode(context, level - 1, x + half, z + half, patches);
        return;
    }
    const Vector2 nodeSize = m_patchSize * static_cast<float>(span);
    const bool top = level + 1 >= m_levels;
    const float end = top ? Far : range(level);
    patches.push_back(
        {{low.x, low.z, nodeSize.x, nodeSize.y},
         {top ? Far : end * (1.0f - MorphShare), end, std::max(nodeSize.x, nodeSize.y) * 0.05f + 0.5f, 0.0f}});
}

void TerrainSurface::Select(const SurfacePrepareContext& context, std::vector<Patch>& patches) const {
    SelectNode(context, m_levels - 1, 0, 0, patches);
}

void TerrainSurface::Prepare(const SurfacePrepareContext& context) {
    if (m_device != &context.device) {
        m_device = &context.device;
        m_vertices.reset();
        m_views.clear();
        m_pipelines.clear();
        m_mapDirty = true;
    }
    if (!m_valid || (!m_vertices && !CreateResources(context.device))) {
        return;
    }
    if (m_mapDirty) {
        UpdateMap(context.device);
    }
    if (m_views.size() <= context.viewIndex) {
        m_views.resize(static_cast<std::size_t>(context.viewIndex) + 1);
    }
    View& view = m_views[context.viewIndex];
    view.count = 0;
    if (context.kind == SurfacePass::Shadow && !m_desc.castsShadows) {
        return;
    }
    std::vector<Patch> patches;
    patches.reserve(256);
    Select(context, patches);
    if (context.kind == SurfacePass::Lit) {
        m_lastPatches = static_cast<std::uint32_t>(patches.size());
        Profiler::Count("Terrain patches", static_cast<double>(patches.size()));
        const float moved = std::min(m_patchSize.x, m_patchSize.y) * 0.25f;
        if (!m_revisionCamera || LengthSquared(context.camera.position - *m_revisionCamera) > moved * moved) {
            m_revisionCamera = context.camera.position;
            ++m_revision;
        }
    }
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

const Pipeline* TerrainSurface::GetPipeline(const SurfaceDrawContext& context) {
    for (const CachedPipeline& cached : m_pipelines) {
        if (cached.kind == context.kind && cached.colorFormat == context.colorFormat &&
            cached.sampleCount == context.sampleCount && HaveSameDepth(cached.depth, context.depth)) {
            return cached.pipeline.get();
        }
    }
    const bool lit = context.kind == SurfacePass::Lit;
    auto pipeline = context.device.CreatePipeline(
        {.vertexShader = m_vertexShader.get(),
         .fragmentShader = lit ? m_fragmentShader.get() : m_depthShader.get(),
         .vertexBuffers = {{.stride = sizeof(PatchVertex),
                            .attributes = {{.location = 0, .format = VertexFormat::Float3, .offset = 0}}},
                           {.stride = sizeof(Patch),
                            .attributes = {{.location = 1, .format = VertexFormat::Float4, .offset = 0},
                                           {.location = 2, .format = VertexFormat::Float4, .offset = sizeof(Vector4)}},
                            .inputRate = VertexInputRate::Instance}},
         .cullMode = CullMode::None,
         .targetFormat = context.colorFormat,
         .depthOnly = !lit,
         .depth = context.depth,
         .sampleCount = context.sampleCount});
    if (!pipeline) {
        Log::GetEngineLogger().Error("The terrain's pipeline could not be created");
        return nullptr;
    }
    m_pipelines.push_back({context.kind, context.colorFormat, context.sampleCount, context.depth, std::move(pipeline)});
    return m_pipelines.back().pipeline.get();
}

void TerrainSurface::Draw(const SurfaceDrawContext& context) {
    if (!m_valid || !m_vertices || context.viewIndex >= m_views.size()) {
        return;
    }
    const View& view = m_views[context.viewIndex];
    if (view.count == 0 || !view.patches) {
        return;
    }
    const Pipeline* pipeline = GetPipeline(context);
    if (!pipeline) {
        return;
    }
    const Heightmap& heightmap = *m_desc.heightmap;
    auto& pass = context.pass;
    pass.BindPipeline(*pipeline);
    const Vector3 camera = context.camera.position;
    pass.PushVertexUniforms(
        1, TerrainUniforms{
               .placement = {m_desc.position.x, m_desc.position.z, static_cast<float>(heightmap.columns),
                             static_cast<float>(heightmap.rows)},
               .grid = {m_desc.size.x / static_cast<float>(heightmap.columns - 1),
                        m_desc.size.z / static_cast<float>(heightmap.rows - 1), static_cast<float>(PatchCells), 0.0f},
               .lodCamera = {camera.x, camera.y, camera.z, 0.0f},
           });
    pass.BindVertexStorageBuffer(0, *m_heights);
    pass.BindVertexBuffer(0, *m_vertices);
    pass.BindVertexBuffer(1, *view.patches);
    pass.BindIndexBuffer(*m_indices, IndexType::UInt32);
    if (context.kind == SurfacePass::Lit) {
        const TerrainLook& look = m_desc.look;
        const auto& layers = look.layers;
        const auto layerUniforms = [](const TerrainLayer& layer) {
            return Vector4{1.0f / std::max(layer.tileSize, 1e-3f), layer.normal ? layer.normalScale : 0.0f,
                           std::clamp(layer.roughness, 0.0f, 1.0f), 0.0f};
        };
        pass.PushFragmentUniforms(
            1, LookUniforms{
                   .mapPlace = {m_desc.position.x, m_desc.position.z, 1.0f / m_desc.size.x, 1.0f / m_desc.size.z},
                   .layer0 = layerUniforms(layers[0]),
                   .layer1 = layerUniforms(layers[1]),
                   .layer2 = layerUniforms(layers[2]),
                   .tint0 = layers[0].tint,
                   .tint1 = layers[1].tint,
                   .tint2 = layers[2].tint,
                   .rules = {look.slopeStart, look.slopeEnd, look.lowHeight, 1.0f / std::max(look.lowBlend, 1e-3f)},
                   .blend = {std::clamp(look.blendSharpness, 0.0f, 1.0f),
                             std::clamp(look.variation.macroVariation, 0.0f, 1.0f), 0.0f, 0.0f},
                   .dryColor = look.variation.dryColor,
                   .bareColor = look.variation.bareColor,
               });
        pass.BindFragmentTexture(0, *m_map, *m_clamped);
        const std::array<std::pair<std::uint32_t, const Texture*>, 4> textures{{
            {3, layers[0].baseColor.Get()},
            {4, layers[0].normal.Get()},
            {5, layers[1].baseColor.Get()},
            {6, layers[1].normal.Get()},
        }};
        for (const auto& [slot, texture] : textures) {
            if (texture) {
                pass.BindFragmentTexture(slot, *texture, *m_repeating);
            }
        }
        // Past the custom surface's own slots, in one the lit pass leaves free; white without a texture.
        const Texture* low = layers[2].baseColor.Get();
        pass.BindFragmentTexture(LowLayerSlot, low ? *low : *m_white, *m_repeating);
    }
    pass.DrawIndexed(m_indexCount, view.count);
}

void TerrainSurface::DrawLit(const SurfaceDrawContext& context) {
    Draw(context);
}

void TerrainSurface::DrawShadow(const SurfaceDrawContext& context) {
    if (m_desc.castsShadows) {
        Draw(context);
    }
}

void TerrainSurface::DrawDepth(const SurfaceDrawContext& context) {
    Draw(context);
}

} // namespace Spot
