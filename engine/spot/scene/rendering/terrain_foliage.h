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

// A kind of plant a TerrainFoliage grows, or anything else small and many, as pebbles: a mesh scattered over the
// ground where its rules allow, each instance at its own size and turn.
struct FoliageLayer {
    AssetRef<Mesh> mesh;
    AssetRef<Material> material;
    // Simpler meshes shown once instances look smaller, most detailed first, as a MeshRenderer's.
    std::vector<MeshRendererLod> lods;
    // Instances per 100 square meters where it grows thickest.
    float density = 2.0f;
    float minScale = 0.8f;
    float maxScale = 1.2f;
    // How far each leans with the ground, from upright at 0 to square with it at 1.
    float alignToGround = 0.0f;
    // How far each sinks into the ground, in meters at a scale of 1, so their feet do not float on slopes.
    float sink = 0.05f;
    // Which of the terrain's layers it grows on, a bit each: 1 the first, 2 the second, 4 the third, as
    // Terrain::GetLayer() says.
    std::uint32_t terrainLayers = 1;
    // Ground steeper than this, in degrees, has none.
    float maxSlope = 30.0f;
    // The heights in the world it grows between.
    float minHeight = -1.0e6f;
    float maxHeight = 1.0e6f;
    // It grows in clumps about clumpSize meters wide, which cover about clumpCoverage of the ground; at a coverage of
    // 1 it grows evenly.
    float clumpSize = 12.0f;
    float clumpCoverage = 1.0f;
    // How much less of it grows where the terrain's first layer is bare (see Terrain::GetVariation()), from 0 to 1.
    float avoidsBare = 1.0f;
    // From -1, growing only where the ground is green, through 0, anywhere, to 1, only where it is dry.
    float dryness = 0.0f;
    // How far, in meters at a scale of 1, it keeps from excluded places.
    float clearance = 0.5f;
    // How far each bends in a full wind, in meters a meter above its foot, the bend growing with the square of the
    // height (see MeshInstance::Make()); 0 stands still.
    float sway = 0.0f;
    // Instances looking smaller than this, as a fraction of the view's height, are not drawn, and those farther than
    // their largest would look so are not even grown.
    float cullScreenSize = 0.01f;
    bool castsShadows = true;

    void Serialize(Archive& archive);
    friend bool operator==(const FoliageLayer&, const FoliageLayer&) = default;
};

// Plants grown over the Terrain of its entity: layers of meshes scattered where each one's rules allow, by the
// terrain's slope, height, layers and patches, in clumps or evenly, off excluded places. It grows square cells of
// them around the camera that draws it, and drops those far behind; the same seed grows the same plants in each cell
// every time, so they need not be saved, and every machine grows the same ones. Each cell keeps its instances in one
// buffer, which each view draws with a command per layer and level of detail (see Renderer3D::DrawMeshInstances()):
// thousands of plants cost the CPU little more than the cells around the camera. Plants have no colliders.
class TerrainFoliage final : public Component {
public:
    TerrainFoliage();
    ~TerrainFoliage() override;

    std::vector<FoliageLayer> layers;
    std::uint32_t seed = 0;
    // The side of the cells it grows and draws by, in meters.
    float cellSize = 32.0f;
    // Floors nothing grows through, unit boxes whose transforms say where they are, sized by their scale.
    std::vector<EntityId> excludedEntities;
    // Center X and Z, then half sizes along them: other places where nothing grows.
    std::vector<Vector4> excludedBoxes;
    // Center X and Z, then radius.
    std::vector<Vector3> excludedDiscs;
    // The wind its plants sway in, along X and Z, from 0, calm, to 1, as strong as their sway says, in gusts rolling
    // along it this fast.
    Vector2 windDirection{0.8f, 0.6f};
    float windStrength = 0.4f;
    float gustSpeed = 1.1f;

    // A plant: the layer it is of, and where it stands.
    struct Plant {
        std::uint32_t layer = 0;
        Matrix4 transform;
        float scale = 1.0f;
    };
    // The plants of a cell, by its coordinates along X and Z in cells, as they are grown: without graphics, for
    // gameplay and tests. Empty without a terrain.
    std::vector<Plant> Grow(int cellX, int cellZ) const;
    // Grows the cells the renderer's camera could see plants in, a few each call unless told to grow all of them now
    // or none are grown yet, and draws them; DrawScene() calls it for every view.
    void Draw(Renderer3D& renderer, bool immediately = false);
    // Grows every cell a camera there, with that vertical field of view, could see plants in now, rather than over
    // the views drawn next, as for a loading screen or a view drawn once.
    void GrowAround(GraphicsDevice& device, Vector3 position, float fieldOfView = 1.0472f);
    // How many cells have their plants grown.
    std::size_t GetGrownCellCount() const { return m_cells.size(); }
    // Plants in the grown cells, all layers together.
    std::size_t GetGrownPlantCount() const;

protected:
    void OnUpdate(float deltaTime) override;
    void OnDisable() override;
    void Serialize(Archive& archive) override;

private:
    struct Run;
    struct Cell;

    // What growing depends on besides the cells' coordinates, to grow them again once it changes.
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
    // Grows what is in reach of the eye and drops what is far out of it, after growing everything again if what it
    // grows from changed; gives each layer's reach, none without a terrain or layers.
    std::vector<float> Update(GraphicsDevice& device, Vector3 eye, float fieldOfView, bool orthographic,
                              bool immediately);
    void Release();
    bool BuildCell(GraphicsDevice& device, const Terrain& terrain, std::int64_t key, int cellX, int cellZ);

    Grown m_grown;
    // The excluded entities' footprints and the boxes, as grown.
    std::vector<Vector4> m_excluded;
    std::unordered_map<std::int64_t, std::unique_ptr<Cell>> m_cells;
    GraphicsDevice* m_device = nullptr;
    // The seconds the wind has blown, which roll its gusts along.
    float m_windTime = 0.0f;
};

} // namespace Spot
