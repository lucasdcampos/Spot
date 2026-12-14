#pragma once

#include "spot/core/ids/asset_ref.h"
#include "spot/core/ids/entity_id.h"
#include "spot/core/math/bounds.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/render/material.h"
#include "spot/render/mesh.h"
#include "spot/render/mesh_instance.h"
#include "spot/render/terrain_surface.h"
#include "spot/scene/component.h"
#include "spot/scene/rendering/mesh_renderer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace Spot {

class Buffer;
class GraphicsDevice;
class Renderer3D;
class Terrain;

struct FoliageLayer {
    AssetRef<Mesh> mesh;
    AssetRef<Material> material;
    std::vector<MeshRendererLod> lods;
    // Instances per 100 m^2.
    float density = 2.0f;
    float minScale = 0.8f;
    float maxScale = 1.2f;
    float alignToGround = 0.0f;
    float sink = 0.05f;
    // Bitmask of terrain layers (1 = layer 0, 2 = layer 1, 4 = layer 2).
    std::uint32_t terrainLayers = 1;
    float maxSlope = 30.0f; // degrees
    float minHeight = -1.0e6f;
    float maxHeight = 1.0e6f;
    float clumpSize = 12.0f;
    float clumpCoverage = 1.0f;
    float avoidsBare = 1.0f;
    // -1 = green only, 0 = anywhere, 1 = dry only.
    float dryness = 0.0f;
    float clearance = 0.5f;
    float sway = 0.0f;
    float cullScreenSize = 0.01f;
    bool castsShadows = true;

    void Serialize(Archive& archive);
    friend bool operator==(const FoliageLayer&, const FoliageLayer&) = default;
};

// Procedurally scatters instanced meshes across the entity's Terrain in camera-local cells (no colliders).
class TerrainFoliage final : public Component {
public:
    TerrainFoliage();
    ~TerrainFoliage() override;

    std::vector<FoliageLayer> layers;
    std::uint32_t seed = 0;
    float cellSize = 32.0f;
    // Unit-box entity footprints where nothing grows.
    std::vector<EntityId> excludedEntities;
    // (centerX, centerZ, halfSizeX, halfSizeZ).
    std::vector<Vector4> excludedBoxes;
    // (centerX, centerZ, radius).
    std::vector<Vector3> excludedDiscs;
    Vector2 windDirection{0.8f, 0.6f};
    float windStrength = 0.4f;
    float gustSpeed = 1.1f;

    struct Plant {
        std::uint32_t layer = 0;
        Matrix4 transform;
        float scale = 1.0f;
    };
    std::vector<Plant> Grow(int cellX, int cellZ) const;
    void Draw(Renderer3D& renderer, bool immediately = false);
    void GrowAround(GraphicsDevice& device, Vector3 position, float fieldOfView = 1.0472f);
    std::size_t GetGrownCellCount() const { return m_cells.size(); }
    std::size_t GetGrownPlantCount() const;

protected:
    void OnUpdate(float deltaTime) override;
    void OnDisable() override;
    void Serialize(Archive& archive) override;

private:
    struct Run;
    struct Cell;

    struct Grown {
        std::vector<FoliageLayer> layers;
        std::uint32_t seed = 0;
        float cellSize = 0.0f;
        std::vector<Vector4> excluded;
        std::vector<Vector3> excludedDiscs;
        const void* heightmap = nullptr;
        Vector3 terrainPosition;
        Vector3 terrainSize;
        TerrainLook look;
        bool operator==(const Grown&) const = default;
    };

    std::vector<Vector4> GatherExcluded() const;
    std::vector<float> Update(GraphicsDevice& device, Vector3 eye, float fieldOfView, bool orthographic,
                              bool immediately);
    void Release();
    bool BuildCell(GraphicsDevice& device, const Terrain& terrain, std::int64_t key, int cellX, int cellZ);

    Grown m_grown;
    std::vector<Vector4> m_excluded;
    std::unordered_map<std::int64_t, std::unique_ptr<Cell>> m_cells;
    GraphicsDevice* m_device = nullptr;
    float m_windTime = 0.0f;
};

} // namespace Spot
