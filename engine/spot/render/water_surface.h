#pragma once

#include "spot/core/math/vector.h"
#include "spot/render/custom_surface.h"
#include "spot/render/surface_patches.h"
#include "spot/render/water_ripples.h"
#include "spot/render/water_waves.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Spot {

class Buffer;
class Pipeline;
class Sampler;
class Shader;
class Texture;

struct WaterDesc {
    // The middle of the water's surface at rest, and the directions of its two sides along X and Z, unit length.
    Vector3 position;
    Vector2 axisX = {1.0f, 0.0f};
    Vector2 axisZ = {0.0f, 1.0f};
    // Meters along each side.
    Vector2 size = {24.0f, 24.0f};
    WaterLook look;
    // Meters across the cells of its finest patches, and how far, in sizes of those patches, the camera sees each level
    // of detail before the next, coarser one.
    float cellSize = 0.5f;
    float detailDistance = 2.0f;
};

// The ripples that things stir on the water, and how strongly they show: how much the near grid and the wide one tilt
// the surface, and how white their foam makes it.
struct WaterStirring {
    std::shared_ptr<WaterRipples> nearGrid;
    std::shared_ptr<WaterRipples> wideGrid;
    float nearGain = 1.6f;
    float wideGain = 1.2f;
    float foamGain = 1.0f;
};

// Water drawn as a custom surface (see Renderer3D::DrawSurface()), over the opaque scene: waves of a sea's spectrum
// that move and gather its surface and tilt it down to ripples a pixel can show, the light the sky, the sun and the
// lamps give it reflected and scattered, what is under it seen through, bent, dimmed and tinted by each meter it goes
// through, and blurred and gathered into the sun's networks of light on the bottom, foam where crests fold, along
// shores and where things stir it, and the view from under it. It fades out softly where it meets what is opaque, so
// shores and what stands in the water show no line. A WaterBody component draws one.
//
// It draws patches of a quadtree over its rectangle, as TerrainSurface draws its own: the same small grid of cells for
// every patch, near ones fine and far ones coarse, with vertices that slide to the next level's grid as the distance
// nears it, so a sea to the horizon is drawn with a few tens of thousands of triangles, and a pond with as many as it
// needs. Waves too short for the cells of a patch, or the pixels of a view, fade out and roughen the surface instead,
// so distant water holds its sun's glitter without shimmering.
class WaterSurface final : public CustomSurface {
public:
    explicit WaterSurface(WaterDesc desc);
    ~WaterSurface() override;

    const WaterDesc& GetDesc() const { return m_desc; }
    // Changes only how the water looks and moves, which the next frame draws.
    void SetLook(const WaterLook& look);
    // The time its waves are at, in seconds.
    void SetTime(double seconds) { m_time = seconds; }
    double GetTime() const { return m_time; }
    void SetStirring(const WaterStirring& stirring) { m_stirring = stirring; }
    const WaterStirring& GetStirring() const { return m_stirring; }
    const WaterWaves& GetWaves() const { return m_waves; }

    // Whether the point, along X and Z, is over the water's rectangle.
    bool Covers(Vector2 position) const;
    // The height of the surface in the world over the point, with the waves, as drawn; the water's level for points
    // that are not over it.
    float GetHeight(Vector2 position) const;
    // The unit normal of the waves' surface there, with the ripples.
    Vector3 GetNormal(Vector2 position) const;
    // Whether the camera of the last view was under the surface.
    bool IsCameraUnder() const { return m_cameraUnder; }
    // The patches the last view drew.
    std::uint32_t GetPatchCount() const { return m_lastPatches; }

    bool DrawsOverScene() const override { return true; }
    bool HasDrawsOverScene(std::uint32_t viewIndex) const override;
    void Prepare(const SurfacePrepareContext& context) override;
    void DrawLit(const SurfaceDrawContext& context) override;

    // The cells of every patch along each side.
    static constexpr std::uint32_t PatchCells = 16;

private:
    struct Patch;
    struct View;

    bool CreateResources(GraphicsDevice& device);
    void UploadRipples(GraphicsDevice& device, const std::shared_ptr<WaterRipples>& grid,
                       std::unique_ptr<Texture>& texture);
    void SelectNode(const SurfacePrepareContext& context, std::uint32_t level, std::uint32_t x, std::uint32_t z,
                    std::vector<Patch>& patches) const;
    const Pipeline* GetPipeline(const SurfaceDrawContext& context, bool underwater);
    // Where a point is in the rectangle's own coordinates, from its first corner along each side.
    Vector2 ToRect(Vector2 position) const;
    Vector2 FromRect(Vector2 along) const;

    WaterDesc m_desc;
    WaterWaves m_waves;
    WaterStirring m_stirring;
    double m_time = 0.0;
    // The device its GPU resources were made on, which another one cannot use.
    GraphicsDevice* m_device = nullptr;
    bool m_valid = true;
    bool m_cameraUnder = false;
    std::uint32_t m_lastPatches = 0;
    std::uint32_t m_patchesX = 1;
    std::uint32_t m_patchesZ = 1;
    std::uint32_t m_levels = 1;
    Vector2 m_patchSize;
    // How far the waves lift and lower the surface and gather it sideways at most, which patches are bounded by.
    float m_waveHeight = 0.0f;
    float m_waveReach = 0.0f;
    // Where the camera's phase origin is: waves are worked out relative to a point near it, kept to whole hundreds of
    // meters so it does not change every frame.
    Vector2 m_waveOrigin;

    std::unique_ptr<Shader> m_vertexShader;
    std::unique_ptr<Shader> m_fragmentShader;
    std::unique_ptr<Shader> m_fullscreenShader;
    std::unique_ptr<Shader> m_underwaterShader;
    std::unique_ptr<Buffer> m_vertices;
    std::unique_ptr<Buffer> m_indices;
    std::uint32_t m_indexCount = 0;
    std::unique_ptr<Texture> m_noise;
    std::unique_ptr<Texture> m_empty;
    std::unique_ptr<Texture> m_nearTexture;
    std::unique_ptr<Texture> m_wideTexture;
    std::unique_ptr<Sampler> m_repeating;
    std::unique_ptr<Sampler> m_clamped;
    std::unique_ptr<Sampler> m_exact;
    std::vector<View> m_views;
    // The patches the last view kept, whose memory the next one reuses.
    std::vector<Patch> m_selected;
    Detail::SurfacePipelines m_pipelines;
};

} // namespace Spot
