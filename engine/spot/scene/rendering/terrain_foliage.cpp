#include "spot/scene/rendering/terrain_foliage.h"

#include "spot/assets/asset_archive.h"
#include "spot/core/debug/profiler.h"
#include "spot/core/io/archive.h"
#include "spot/core/math/noise.h"
#include "spot/core/math/quaternion.h"
#include "spot/graphics/buffer.h"
#include "spot/graphics/graphics_device.h"
#include "spot/render/renderer_3d.h"
#include "spot/scene/entity.h"
#include "spot/scene/rendering/terrain.h"
#include "spot/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace Spot {

namespace {

constexpr float Tau = 6.2831853f;
constexpr float Infinity = std::numeric_limits<float>::infinity();
// Cells grown in one view besides the nearest, which grow at once, so walking into new ground spreads the work.
constexpr int CellsPerDraw = 2;
// Cells this many of their sides past where anything in them could be seen are dropped.
constexpr float KeepMargin = 2.0f;
// The farthest any layer is grown, whatever its sizes say.
constexpr float MaxReach = 4000.0f;
// Out of the camera's view, plants that cast shadows are still drawn this near, as their shadows may fall in it.
constexpr float ShadowCasterReach = 80.0f;

class Random {
public:
    explicit Random(std::uint32_t seed) : m_state(seed) {}

    // A permuted congruential generator: well spread from any seed, the same everywhere.
    float Next() {
        m_state = m_state * 747796405u + 2891336453u;
        std::uint32_t word = ((m_state >> ((m_state >> 28u) + 4u)) ^ m_state) * 277803737u;
        word = (word >> 22u) ^ word;
        return static_cast<float>(word >> 8) / 16777216.0f;
    }

private:
    std::uint32_t m_state;
};

std::uint32_t Hash(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    std::uint32_t hash = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du ^
                         (d + 0x27D4EB2Fu) * 0x27D4EB2Du;
    hash ^= hash >> 15;
    hash *= 0x2C1B3C6Du;
    hash ^= hash >> 12;
    hash *= 0x297A2D39u;
    hash ^= hash >> 15;
    return hash;
}

std::int64_t GetCellKey(int x, int z) {
    return (static_cast<std::int64_t>(x) << 32) | static_cast<std::uint32_t>(z);
}

// How far the point is from the nearest excluded place, negative inside it.
float GetClearance(float x, float z, std::span<const Vector4> boxes, std::span<const Vector3> discs) {
    float clearance = Infinity;
    for (const Vector4& box : boxes) {
        clearance = std::min(clearance, std::max(std::abs(x - box.x) - box.z, std::abs(z - box.y) - box.w));
    }
    for (const Vector3& disc : discs) {
        clearance = std::min(clearance, std::hypot(x - disc.x, z - disc.y) - disc.z);
    }
    return clearance;
}

// What a layer is drawn with at each level of detail, and the screen sizes it shows at, as MeshRenderer's levels.
struct Level {
    const Mesh* mesh = nullptr;
    float minSize = 0.0f;
    float maxSize = Infinity;
};

std::vector<Level> GetLevels(const FoliageLayer& layer) {
    std::vector<Level> levels;
    if (!layer.mesh) {
        return levels;
    }
    levels.push_back({layer.mesh.Get(), 0.0f, Infinity});
    for (const MeshRendererLod& lod : layer.lods) {
        if (!lod.mesh) {
            break;
        }
        levels.back().minSize = lod.screenSize;
        levels.push_back({lod.mesh.Get(), 0.0f, lod.screenSize});
    }
    levels.back().minSize = std::max(levels.back().minSize, layer.cullScreenSize);
    return levels;
}

// The plants of a cell, nearer the start the lower their layer.
std::vector<TerrainFoliage::Plant> GrowCell(const Terrain& terrain, std::span<const FoliageLayer> layers,
                                            std::uint32_t seed, float cellSize, std::span<const Vector4> boxes,
                                            std::span<const Vector3> discs, int cellX, int cellZ) {
    std::vector<TerrainFoliage::Plant> plants;
    const float size = std::max(cellSize, 1.0f);
    for (std::uint32_t index = 0; index < layers.size(); ++index) {
        const FoliageLayer& layer = layers[index];
        Random random(Hash(static_cast<std::uint32_t>(cellX), static_cast<std::uint32_t>(cellZ), seed, index));
        const float wanted = std::max(layer.density, 0.0f) * size * size / 100.0f;
        const auto candidates = static_cast<int>(wanted) + (random.Next() < wanted - std::floor(wanted) ? 1 : 0);
        const float minSlopeCosine = std::cos(std::clamp(layer.maxSlope, 0.0f, 90.0f) / 57.2957795f);
        for (int candidate = 0; candidate < candidates; ++candidate) {
            // Every candidate takes the same draws whatever its fate, so changing a rule leaves the others in place.
            const float x = (static_cast<float>(cellX) + random.Next()) * size;
            const float z = (static_cast<float>(cellZ) + random.Next()) * size;
            const float roll = random.Next();
            const float scale = layer.minScale + (layer.maxScale - layer.minScale) * random.Next();
            const float yaw = random.Next() * Tau;
            // The cheapest reasons first: off the terrain, out of the clumps, then what the ground is there.
            const Vector3 point{x, 0.0f, z};
            if (!terrain.Contains(point)) {
                continue;
            }
            float chance = 1.0f;
            if (layer.clumpCoverage < 1.0f) {
                const float clumps = GetFractalNoise(x / std::max(layer.clumpSize, 0.5f),
                                                     z / std::max(layer.clumpSize, 0.5f), 2, seed * 31u + index * 7u);
                chance *= GetNoiseCover(clumps, 2, layer.clumpCoverage);
                if (roll >= chance) {
                    continue;
                }
            }
            const float height = terrain.GetHeight(point);
            const Vector3 normal = terrain.GetNormal(point);
            if (normal.y < minSlopeCosine || height < layer.minHeight || height > layer.maxHeight ||
                ((layer.terrainLayers >> terrain.look.GetLayerAt(normal, height)) & 1u) == 0) {
                continue;
            }
            const float dryness = std::clamp(layer.dryness, -1.0f, 1.0f);
            if (layer.avoidsBare > 0.0f || dryness != 0.0f) {
                const Vector2 patches = terrain.GetVariation(point);
                chance *= 1.0f - std::clamp(layer.avoidsBare, 0.0f, 1.0f) * patches.y;
                chance *= dryness >= 0.0f ? 1.0f - dryness + dryness * patches.x : 1.0f + dryness * patches.x;
            }
            if (roll >= chance || GetClearance(x, z, boxes, discs) < layer.clearance * scale) {
                continue;
            }
            Vector3 up{0.0f, 1.0f, 0.0f};
            const float align = std::clamp(layer.alignToGround, 0.0f, 1.0f);
            if (align > 0.0f) {
                up = Normalize(up + (normal - up) * align);
            }
            Quaternion rotation = Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, yaw);
            const Vector3 axis = Cross(Vector3{0.0f, 1.0f, 0.0f}, up);
            if (LengthSquared(axis) > 1e-8f) {
                rotation =
                    Quaternion::FromAxisAngle(Normalize(axis), std::acos(std::clamp(up.y, -1.0f, 1.0f))) * rotation;
            }
            plants.push_back({.layer = index,
                              .transform = Matrix4::Translation({x, height - layer.sink * scale, z}) *
                                           Matrix4::Rotation(rotation) * Matrix4::Scale({scale, scale, scale}),
                              .scale = scale});
        }
    }
    return plants;
}

// The planes of a view, normals inward with their distance from the origin in w, from its view and projection.
std::array<Vector4, 6> GetViewPlanes(const Matrix4& viewProjection) {
    const auto row = [&](int index) {
        const auto at = [&](const Vector4& column) {
            return index == 0 ? column.x : index == 1 ? column.y : index == 2 ? column.z : column.w;
        };
        const auto& columns = viewProjection.columns;
        return Vector4{at(columns[0]), at(columns[1]), at(columns[2]), at(columns[3])};
    };
    const Vector4 x = row(0);
    const Vector4 y = row(1);
    const Vector4 z = row(2);
    const Vector4 w = row(3);
    std::array<Vector4, 6> planes{w + x, w - x, w + y, w - y, z, w - z};
    for (Vector4& plane : planes) {
        const float length = std::sqrt(plane.x * plane.x + plane.y * plane.y + plane.z * plane.z);
        plane = length > 0.0f ? plane / length : Vector4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    return planes;
}

bool IsInView(const std::array<Vector4, 6>& planes, const BoundingSphere& sphere) {
    for (const Vector4& plane : planes) {
        if (plane.x * sphere.center.x + plane.y * sphere.center.y + plane.z * sphere.center.z + plane.w <
            -sphere.radius) {
            return false;
        }
    }
    return true;
}

BoundingSphere Enclose(std::span<const MeshInstance> instances) {
    Vector3 low{Infinity, Infinity, Infinity};
    Vector3 high{-Infinity, -Infinity, -Infinity};
    for (const MeshInstance& instance : instances) {
        const Vector4& bounds = instance.bounds;
        low = {std::min(low.x, bounds.x - bounds.w), std::min(low.y, bounds.y - bounds.w),
               std::min(low.z, bounds.z - bounds.w)};
        high = {std::max(high.x, bounds.x + bounds.w), std::max(high.y, bounds.y + bounds.w),
                std::max(high.z, bounds.z + bounds.w)};
    }
    return {(low + high) * 0.5f, Length(high - low) * 0.5f};
}

} // namespace

// A layer's plants at one of its levels of detail: a range of the cell's instances, with the smallest and largest
// of their bounds, which say from how far the level may show.
struct TerrainFoliage::Run {
    std::uint32_t layer = 0;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    Level level;
    BoundingSphere bounds;
    float minRadius = 0.0f;
    float maxRadius = 0.0f;
};

struct TerrainFoliage::Cell {
    std::vector<MeshInstance> instances;
    std::unique_ptr<Buffer> buffer;
    std::vector<Run> runs;
    BoundingSphere bounds;
    std::size_t plants = 0;
};

TerrainFoliage::TerrainFoliage() = default;
TerrainFoliage::~TerrainFoliage() = default;

void FoliageLayer::Serialize(Archive& archive) {
    archive.Field("mesh", mesh);
    archive.Field("material", material);
    archive.Field("lods", lods, {.tooltip = "Simpler meshes shown once plants look small, most detailed first"});
    archive.Field("density", density,
                  {.min = 0.0f, .max = 10000.0f, .speed = 0.05f, .tooltip = "Per 100 square meters, where thickest"});
    archive.Field("minScale", minScale, {.min = 0.01f, .max = 100.0f, .speed = 0.01f});
    archive.Field("maxScale", maxScale, {.min = 0.01f, .max = 100.0f, .speed = 0.01f});
    archive.Field("alignToGround", alignToGround,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "From upright to square with the ground"});
    archive.Field("sink", sink, {.min = 0.0f, .max = 10.0f, .speed = 0.01f, .tooltip = "Meters into the ground"});
    archive.Field("terrainLayers", terrainLayers,
                  {.tooltip = "The terrain's layers it grows on: 1 the first, 2 the second, 4 the third, added up"});
    archive.Field("maxSlope", maxSlope, {.min = 0.0f, .max = 90.0f, .speed = 0.1f, .tooltip = "In degrees"});
    archive.Field("minHeight", minHeight, {.min = -1.0e6f, .max = 1.0e6f, .speed = 0.1f});
    archive.Field("maxHeight", maxHeight, {.min = -1.0e6f, .max = 1.0e6f, .speed = 0.1f});
    archive.Field("clumpSize", clumpSize,
                  {.min = 0.5f, .max = 1000.0f, .speed = 0.1f, .tooltip = "About how wide its clumps are"});
    archive.Field("clumpCoverage", clumpCoverage,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How much of the ground its clumps cover"});
    archive.Field("avoidsBare", avoidsBare,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How much less grows on bare ground"});
    archive.Field("dryness", dryness,
                  {.min = -1.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "From only on green ground to only on dry"});
    archive.Field("clearance", clearance,
                  {.min = 0.0f, .max = 100.0f, .speed = 0.01f, .tooltip = "Meters kept from excluded places"});
    archive.Field("sway", sway,
                  {.min = 0.0f,
                   .max = 10.0f,
                   .speed = 0.01f,
                   .tooltip = "Meters it bends in a full wind a meter above its foot, more higher up"});
    archive.Field("cullScreenSize", cullScreenSize,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.001f, .tooltip = "Smaller on screen, it is not drawn"});
    archive.Field("castsShadows", castsShadows);
}

std::vector<Vector4> TerrainFoliage::GatherExcluded() const {
    std::vector<Vector4> excluded = excludedBoxes;
    for (const EntityId id : excludedEntities) {
        if (const Entity* floor = GetScene().GetEntity(id)) {
            const auto& axes = floor->GetTransform().GetWorldMatrix().columns;
            excluded.push_back({axes[3].x, axes[3].z,
                                0.5f * (std::abs(axes[0].x) + std::abs(axes[1].x) + std::abs(axes[2].x)),
                                0.5f * (std::abs(axes[0].z) + std::abs(axes[1].z) + std::abs(axes[2].z))});
        }
    }
    return excluded;
}

std::vector<TerrainFoliage::Plant> TerrainFoliage::Grow(int cellX, int cellZ) const {
    const Terrain* terrain = GetEntity().GetComponent<Terrain>();
    if (!terrain || !terrain->heightmap || !terrain->heightmap->IsValid()) {
        return {};
    }
    return GrowCell(*terrain, layers, seed, cellSize, GatherExcluded(), excludedDiscs, cellX, cellZ);
}

std::size_t TerrainFoliage::GetGrownPlantCount() const {
    std::size_t count = 0;
    for (const auto& [key, cell] : m_cells) {
        count += cell->plants;
    }
    return count;
}

bool TerrainFoliage::BuildCell(GraphicsDevice& device, const Terrain& terrain, std::int64_t key, int cellX, int cellZ) {
    auto cell = std::make_unique<Cell>();
    const std::vector<Plant> plants = GrowCell(terrain, m_grown.layers, m_grown.seed, m_grown.cellSize, m_excluded,
                                               m_grown.excludedDiscs, cellX, cellZ);
    cell->plants = plants.size();
    // Each level of detail of a layer is a run of instances of all its plants, which the shaders keep only where the
    // level shows; all levels take the first's bounds, so one and only one of them shows at any size.
    for (std::size_t from = 0; from < plants.size();) {
        const std::uint32_t index = plants[from].layer;
        std::size_t to = from;
        while (to < plants.size() && plants[to].layer == index) {
            ++to;
        }
        const FoliageLayer& layer = m_grown.layers[index];
        const std::vector<Level> levels = GetLevels(layer);
        const BoundingSphere meshBounds = levels.empty() ? BoundingSphere{} : levels.front().mesh->GetBounds();
        for (const Level& level : levels) {
            Run run{.layer = index, .first = static_cast<std::uint32_t>(cell->instances.size()), .level = level};
            run.minRadius = Infinity;
            for (std::size_t i = from; i < to; ++i) {
                cell->instances.push_back(
                    MeshInstance::Make(plants[i].transform, meshBounds, level.minSize, level.maxSize, layer.sway));
                run.minRadius = std::min(run.minRadius, cell->instances.back().bounds.w);
                run.maxRadius = std::max(run.maxRadius, cell->instances.back().bounds.w);
            }
            run.count = static_cast<std::uint32_t>(cell->instances.size()) - run.first;
            run.bounds = Enclose(std::span(cell->instances).subspan(run.first, run.count));
            cell->runs.push_back(run);
        }
        from = to;
    }
    if (!cell->instances.empty()) {
        cell->buffer = device.CreateBuffer(BufferUsage::Storage, cell->instances);
        if (!cell->buffer) {
            return false;
        }
        cell->bounds = Enclose(cell->instances);
    }
    m_cells[key] = std::move(cell);
    return true;
}

std::vector<float> TerrainFoliage::Update(GraphicsDevice& device, Vector3 eye, float fieldOfView, bool orthographic,
                                          bool immediately) {
    SPOT_PROFILE_SCOPE("TerrainFoliage::Update");
    const Terrain* terrain = GetEntity().GetComponent<Terrain>();
    if (!terrain || !terrain->heightmap || !terrain->heightmap->IsValid() || layers.empty()) {
        Release();
        return {};
    }
    Grown now{.layers = layers,
              .seed = seed,
              .cellSize = std::max(cellSize, 1.0f),
              .excluded = GatherExcluded(),
              .excludedDiscs = excludedDiscs,
              .heightmap = terrain->heightmap.Get(),
              .terrainPosition = terrain->GetEntity().GetTransform().GetWorldPosition(),
              .terrainSize = terrain->size,
              .look = terrain->look};
    if (m_device != &device || !(now == m_grown)) {
        Release();
        m_device = &device;
        m_grown = std::move(now);
        m_excluded = m_grown.excluded;
    }
    // With nothing grown yet, as when a map starts, everything in reach grows at once rather than popping in.
    immediately = immediately || m_cells.empty();

    // How far each layer could be seen: its largest plants at the size it stops being drawn at.
    const float tangent = std::tan(std::max(fieldOfView, 1e-3f) * 0.5f);
    std::vector<float> reaches(m_grown.layers.size(), 0.0f);
    float reach = 0.0f;
    for (std::size_t i = 0; i < m_grown.layers.size(); ++i) {
        const FoliageLayer& layer = m_grown.layers[i];
        if (!layer.mesh) {
            continue;
        }
        const BoundingSphere bounds = layer.mesh->GetBounds();
        const float largest = (bounds.radius + Length(bounds.center)) * std::max(layer.maxScale, layer.minScale);
        reaches[i] = orthographic || layer.cullScreenSize <= 0.0f
                         ? MaxReach
                         : std::min(largest / (layer.cullScreenSize * tangent), MaxReach);
        reach = std::max(reach, reaches[i]);
    }
    const float side = m_grown.cellSize;
    const auto distanceTo = [&](int x, int z) {
        const float nearX = std::clamp(eye.x, static_cast<float>(x) * side, static_cast<float>(x + 1) * side);
        const float nearZ = std::clamp(eye.z, static_cast<float>(z) * side, static_cast<float>(z + 1) * side);
        return std::hypot(eye.x - nearX, eye.z - nearZ);
    };

    // Grows the cells in reach, the nearest first, and drops those well out of it.
    struct Wanted {
        float distance;
        int x;
        int z;
    };

    // Only the cells over the terrain, however far a narrow view could see.
    std::vector<Wanted> wanted;
    const Vector3 origin = m_grown.terrainPosition;
    const Vector3 extent = m_grown.terrainSize;
    const int lowX = static_cast<int>(std::floor(std::max(eye.x - reach, origin.x) / side));
    const int highX = static_cast<int>(std::floor(std::min(eye.x + reach, origin.x + extent.x) / side));
    const int lowZ = static_cast<int>(std::floor(std::max(eye.z - reach, origin.z) / side));
    const int highZ = static_cast<int>(std::floor(std::min(eye.z + reach, origin.z + extent.z) / side));
    for (int z = lowZ; z <= highZ; ++z) {
        for (int x = lowX; x <= highX; ++x) {
            const float distance = distanceTo(x, z);
            if (distance <= reach && !m_cells.contains(GetCellKey(x, z))) {
                wanted.push_back({distance, x, z});
            }
        }
    }
    Profiler::Count("Foliage cells", static_cast<double>(m_cells.size()));
    std::ranges::sort(wanted, {}, &Wanted::distance);
    SPOT_PROFILE_SCOPE("TerrainFoliage::GrowCells");
    int grown = 0;
    for (const Wanted& cell : wanted) {
        if (!immediately && cell.distance > side && grown >= CellsPerDraw) {
            break;
        }
        if (!BuildCell(device, *terrain, GetCellKey(cell.x, cell.z), cell.x, cell.z)) {
            break;
        }
        ++grown;
    }
    Profiler::Count("Foliage cells grown", static_cast<double>(grown));
    std::erase_if(m_cells, [&](const auto& entry) {
        const auto x = static_cast<int>(entry.first >> 32);
        const auto z = static_cast<int>(static_cast<std::int32_t>(entry.first & 0xffffffff));
        return distanceTo(x, z) > reach + side * KeepMargin;
    });
    return reaches;
}

void TerrainFoliage::GrowAround(GraphicsDevice& device, Vector3 position, float fieldOfView) {
    SPOT_PROFILE_SCOPE("TerrainFoliage::GrowAround");
    Update(device, position, fieldOfView, false, true);
}

void TerrainFoliage::Draw(Renderer3D& renderer, bool immediately) {
    SPOT_PROFILE_SCOPE("TerrainFoliage::Draw");
    const Camera3D& camera = renderer.GetCamera();
    const bool orthographic = camera.orthographic;
    const std::vector<float> reaches =
        Update(renderer.GetDevice(), camera.position, camera.fieldOfView, orthographic, immediately);
    if (reaches.empty()) {
        return;
    }

    renderer.DrawWind({.direction = {windDirection.x, 0.0f, windDirection.y},
                       .strength = windStrength,
                       .time = m_windTime * gustSpeed});

    // Each run in view, or casting shadows into it, whose plants could show at its level's sizes from where the
    // camera is: commands cost the CPU, which most runs around the camera would waste.
    static const Material DefaultMaterial;
    const float tangent = std::tan(std::max(camera.fieldOfView, 1e-3f) * 0.5f);
    const Vector3 eye = camera.position;
    SPOT_PROFILE_SCOPE("TerrainFoliage::Submit");
    const std::array<Vector4, 6> view = GetViewPlanes(renderer.GetViewProjection());
    for (const auto& [key, cell] : m_cells) {
        if (cell->runs.empty()) {
            continue;
        }
        const bool seen = IsInView(view, cell->bounds);
        if (!seen && Length(cell->bounds.center - eye) - cell->bounds.radius > ShadowCasterReach) {
            continue;
        }
        for (const Run& run : cell->runs) {
            const FoliageLayer& layer = m_grown.layers[run.layer];
            const float near = std::max(Length(run.bounds.center - eye) - run.bounds.radius, 0.0f);
            const float far = Length(run.bounds.center - eye) + run.bounds.radius;
            if (near > reaches[run.layer] || (!(seen && IsInView(view, run.bounds)) && !layer.castsShadows)) {
                continue;
            }
            if (!orthographic) {
                const float largest = near > 0.0f ? run.maxRadius / (near * tangent) : Infinity;
                const float smallest = run.minRadius / (std::max(far, 1e-3f) * tangent);
                if (largest < run.level.minSize || smallest >= run.level.maxSize) {
                    continue;
                }
            }
            renderer.DrawMeshInstances(*run.level.mesh, layer.material ? *layer.material : DefaultMaterial,
                                       {.buffer = cell->buffer.get(),
                                        .instances = cell->instances,
                                        .first = run.first,
                                        .count = run.count,
                                        .bounds = run.bounds,
                                        .castsShadows = layer.castsShadows});
        }
    }
}

void TerrainFoliage::Release() {
    m_cells.clear();
    m_device = nullptr;
    m_grown = {};
    m_excluded.clear();
}

void TerrainFoliage::OnUpdate(float deltaTime) {
    m_windTime = std::fmod(m_windTime + deltaTime, 3600.0f);
}

void TerrainFoliage::OnDisable() {
    Release();
}

void TerrainFoliage::Serialize(Archive& archive) {
    archive.Field("layers", layers, {.tooltip = "What grows, each by its own rules"});
    archive.Field("seed", seed, {.tooltip = "Another seed grows other plants in other places"});
    archive.Field(
        "cellSize", cellSize,
        {.min = 4.0f, .max = 512.0f, .speed = 0.5f, .tooltip = "The side of the cells it grows by, in meters"});
    archive.Field("excludedEntities", excludedEntities,
                  {.tooltip = "Floors nothing grows through: unit boxes, sized by their transforms"});
    archive.Field("excludedBoxes", excludedBoxes, {.tooltip = "Center X and Z, then half sizes along them"});
    archive.Field("excludedDiscs", excludedDiscs, {.tooltip = "Center X and Z, then radius"});
    archive.Field("windDirection", windDirection, {.tooltip = "Along X and Z"});
    archive.Field("windStrength", windStrength,
                  {.min = 0.0f, .max = 2.0f, .speed = 0.01f, .tooltip = "From calm to as strong as plants sway for"});
    archive.Field("gustSpeed", gustSpeed, {.min = 0.0f, .max = 10.0f, .speed = 0.01f});
    if (archive.IsLoading()) {
        Release();
    }
}

} // namespace Spot
