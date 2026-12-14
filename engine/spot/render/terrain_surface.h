#pragma once

#include "spot/assets/heightmap.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/core/math/color.h"
#include "spot/core/math/vector.h"
#include "spot/render/custom_surface.h"
#include "spot/render/surface_patches.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace Spot {

class Buffer;
class Pipeline;
class Sampler;
class Shader;
class Texture;

struct TerrainLayer {
    AssetRef<Texture> baseColor;
    AssetRef<Texture> normal;
    Color tint = Color::White;
    float tileSize = 4.0f;
    float roughness = 0.9f;
    float normalScale = 1.0f;

    bool operator==(const TerrainLayer&) const = default;
};

struct TerrainVariation {
    float patchSize = 30.0f;
    float dryness = 0.0f;
    Color dryColor{0.3f, 0.25f, 0.085f, 1.0f};
    float bareness = 0.0f;
    Color bareColor{0.11f, 0.065f, 0.035f, 1.0f};
    float macroVariation = 0.0f;
    std::uint32_t seed = 0;

    // Returns (dryness, bareness) in [0, 1] at world XZ.
    Vector2 Sample(Vector2 position) const;
    bool HasSamePatches(const TerrainVariation& other) const;

    bool operator==(const TerrainVariation&) const = default;
};

// Layer 0 = base, layer 1 = steep slopes (slopeStart..slopeEnd deg), layer 2 = below lowHeight (no normal map).
struct TerrainLook {
    std::array<TerrainLayer, 3> layers;
    float slopeStart = 32.0f;
    float slopeEnd = 42.0f;
    float lowHeight = -1.0e6f;
    float lowBlend = 1.0f;
    float blendSharpness = 0.5f;
    TerrainVariation variation;

    Vector2 GetCover(Vector3 normal, float height) const;
    std::size_t GetLayerAt(Vector3 normal, float height) const;

    bool operator==(const TerrainLook&) const = default;
};

struct TerrainDesc {
    std::shared_ptr<const Heightmap> heightmap;
    Vector3 position;
    Vector3 size = {256.0f, 32.0f, 256.0f};
    TerrainLook look;
    bool castsShadows = true;
    // LOD transition distance in multiples of the finest patch size.
    float detailDistance = 3.0f;
};

// CDLOD quadtree terrain surface with geomorphing and patch skirts.
class TerrainSurface final : public CustomSurface {
public:
    explicit TerrainSurface(TerrainDesc desc);
    ~TerrainSurface() override;

    const TerrainDesc& GetDesc() const { return m_desc; }
    void SetLook(const TerrainLook& look);
    void SetCastsShadows(bool castsShadows) { m_desc.castsShadows = castsShadows; }
    std::uint32_t GetPatchCount() const { return m_lastPatches; }

    float GetHeight(Vector2 position) const;
    Vector3 GetNormal(Vector2 position) const;

    void Prepare(const SurfacePrepareContext& context) override;
    void DrawLit(const SurfaceDrawContext& context) override;
    void DrawShadow(const SurfaceDrawContext& context) override;
    void DrawDepth(const SurfaceDrawContext& context) override;
    std::optional<std::uint64_t> GetShadowRevision() const override;

    static constexpr std::uint32_t PatchCells = 32;

private:
    struct Patch;
    struct View;

    bool CreateResources(GraphicsDevice& device);
    void UpdateMap(GraphicsDevice& device);
    void SelectNode(const SurfacePrepareContext& context, std::uint32_t level, std::uint32_t x, std::uint32_t z,
                    std::vector<Patch>& patches) const;
    const Pipeline* GetPipeline(const SurfaceDrawContext& context);
    void Draw(const SurfaceDrawContext& context);
    Vector2 ToGrid(Vector2 position) const;

    TerrainDesc m_desc;
    bool m_valid = false;
    GraphicsDevice* m_device = nullptr;
    bool m_mapDirty = true;
    std::uint64_t m_revision = 1;
    std::uint32_t m_patchesX = 0;
    std::uint32_t m_patchesZ = 0;
    std::uint32_t m_levels = 1;
    std::vector<std::vector<Vector2>> m_heightRanges;
    Vector2 m_patchSize;

    std::unique_ptr<Shader> m_vertexShader;
    std::unique_ptr<Shader> m_fragmentShader;
    std::unique_ptr<Shader> m_depthShader;
    std::unique_ptr<Buffer> m_heights;
    std::unique_ptr<Texture> m_map;
    std::unique_ptr<Texture> m_white;
    std::unique_ptr<Buffer> m_vertices;
    std::unique_ptr<Buffer> m_indices;
    std::uint32_t m_indexCount = 0;
    std::unique_ptr<Sampler> m_repeating;
    std::unique_ptr<Sampler> m_clamped;
    std::vector<View> m_views;
    std::vector<Patch> m_selected;
    Detail::SurfacePipelines m_pipelines;
    std::uint32_t m_lastPatches = 0;
    // Camera position at last shadow revision bump; LOD follows the camera, so cached shadows refresh once it moves enough.
    std::optional<Vector3> m_revisionCamera;
};

} // namespace Spot
