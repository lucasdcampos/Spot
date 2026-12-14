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

// One layer of a terrain's ground: textures repeating across it from above, every tileSize meters.
struct TerrainLayer {
    AssetRef<Texture> baseColor;
    // Tangent-space, X and Y in red and green.
    AssetRef<Texture> normal;
    Color tint = Color::White;
    float tileSize = 4.0f;
    float roughness = 0.9f;
    float normalScale = 1.0f;

    bool operator==(const TerrainLayer&) const = default;
};

// Patches across a terrain's first layer, each drifting by itself from noise, so dry and bare ground mix in every
// combination with long, soft changes between them: the ground of a meadow rather than one even lawn. Both follow the
// layer's own texture: dry ground keeps its grain in another color, and bare ground shows in its darkest gaps first,
// more of them where the patches are barer. None by default.
struct TerrainVariation {
    // About how wide the patches are, in meters; they vary a lot around it.
    float patchSize = 30.0f;
    // How much of the first layer is dry, from 0 to 1, and the color it takes there, at its texture's average
    // brightness.
    float dryness = 0.0f;
    Color dryColor{0.3f, 0.25f, 0.085f, 1.0f};
    // How much bare ground shows through the first layer, from 0 to 1, and its color, at the texture's average
    // brightness.
    float bareness = 0.0f;
    Color bareColor{0.11f, 0.065f, 0.035f, 1.0f};
    // How much the ground's brightness drifts across the terrain, beyond its textures' repeats, from 0 to 1, so they do
    // not show as a grid from afar.
    float macroVariation = 0.0f;
    std::uint32_t seed = 0;

    // How dry and how bare the first layer is at a point along X and Z in the world, each from 0 to 1, as drawn.
    Vector2 Sample(Vector2 position) const;
    // Whether the patches change with any of the other's settings, colors and macro variation aside.
    bool HasSamePatches(const TerrainVariation& other) const;

    bool operator==(const TerrainVariation&) const = default;
};

// How a terrain's ground looks: its first layer everywhere but where the others cover it, the second on slopes steeper
// than slopeStart (fully past slopeEnd, in degrees), as rock on cliffs, and the third below lowHeight (fully lowBlend
// meters under it, in the world), as sand along a shore, except where the second covers it. The third layer has no
// normal map, as low ground is mostly flat. Where layers meet, each one's brighter texels, taken as its higher ground,
// show through first, as blendSharpness says, so edges follow the textures rather than smearing them together.
struct TerrainLook {
    std::array<TerrainLayer, 3> layers;
    float slopeStart = 32.0f;
    float slopeEnd = 42.0f;
    // Very low by default, so no ground is low enough.
    float lowHeight = -1.0e6f;
    float lowBlend = 1.0f;
    // From 0, blending layers evenly across their rules' ranges, to 1, where they meet along their textures' detail.
    float blendSharpness = 0.5f;
    TerrainVariation variation;

    // How much the second and the third layers cover ground of that normal and height in the world, each by its own
    // rule, before the second covers the third.
    Vector2 GetCover(Vector3 normal, float height) const;
    // The layer covering most of such ground, as drawn: 0, 1 or 2.
    std::size_t GetLayerAt(Vector3 normal, float height) const;

    bool operator==(const TerrainLook&) const = default;
};

struct TerrainDesc {
    std::shared_ptr<const Heightmap> heightmap;
    // Where the heightmap's first sample is, at its lowest: the terrain spans size.x along X and size.z along Z from
    // there, and size.y up for samples at their highest.
    Vector3 position;
    Vector3 size = {256.0f, 32.0f, 256.0f};
    TerrainLook look;
    bool castsShadows = true;
    // How far, in sizes of its finest patches, the camera sees each level of detail before the next, coarser one;
    // larger keeps more detail farther, at more triangles.
    float detailDistance = 3.0f;
};

// Ground drawn from a heightmap, as a custom surface (see Renderer3D::DrawSurface()), which draws it lit and shadowed,
// casting shadows and in the camera's depth, as the engine's meshes are.
//
// It draws the same small grid of 32 by 32 cells for every patch of a quadtree over the terrain, raised by the heights
// in its vertex shader: patches near the camera are small, as fine as the heightmap, and farther ones twice as large
// at each level. Each view keeps only the patches it sees, so shadow maps and probe captures draw a little of it, and
// vertices slide toward the next level's grid as the distance nears it (geomorphing, as CDLOD does), so levels meet
// without cracks and change without popping. Skirts hang under each patch's edges as well. Levels follow the camera
// the frame is seen through, in every view, so shadows match the ground.
class TerrainSurface final : public CustomSurface {
public:
    // The heightmap must be valid; the surface draws nothing otherwise.
    explicit TerrainSurface(TerrainDesc desc);
    ~TerrainSurface() override;

    const TerrainDesc& GetDesc() const { return m_desc; }
    // Changes only how the ground looks, which the next frame draws.
    void SetLook(const TerrainLook& look);
    void SetCastsShadows(bool castsShadows) { m_desc.castsShadows = castsShadows; }
    // The patches the last view drew.
    std::uint32_t GetPatchCount() const { return m_lastPatches; }

    // The ground's height in the world at a point along X and Z, as drawn at its finest; the nearest edge's outside.
    float GetHeight(Vector2 position) const;
    // The ground's normal there.
    Vector3 GetNormal(Vector2 position) const;

    void Prepare(const SurfacePrepareContext& context) override;
    void DrawLit(const SurfaceDrawContext& context) override;
    void DrawShadow(const SurfaceDrawContext& context) override;
    void DrawDepth(const SurfaceDrawContext& context) override;
    std::optional<std::uint64_t> GetShadowRevision() const override;

    // The cells of every patch along each side.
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
    // The device its GPU resources were made on, which another one cannot use.
    GraphicsDevice* m_device = nullptr;
    bool m_mapDirty = true;
    std::uint64_t m_revision = 1;
    // Patches of the finest level along X and Z, the levels above it, and each level's lowest and highest heights per
    // patch, for culling.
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
    // The patches the last view kept, whose memory the next one reuses.
    std::vector<Patch> m_selected;
    Detail::SurfacePipelines m_pipelines;
    std::uint32_t m_lastPatches = 0;
    // Where the camera was when the shadow revision last changed: levels follow it, so shadows kept of the ground are
    // drawn again once it has moved a good part of a patch.
    std::optional<Vector3> m_revisionCamera;
};

} // namespace Spot
