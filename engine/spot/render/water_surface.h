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
    Vector3 position;
    Vector2 axisX = {1.0f, 0.0f};
    Vector2 axisZ = {0.0f, 1.0f};
    Vector2 size = {24.0f, 24.0f};
    WaterLook look;
    float cellSize = 0.5f;
    float detailDistance = 2.0f;
};

struct WaterStirring {
    std::shared_ptr<WaterRipples> nearGrid;
    std::shared_ptr<WaterRipples> wideGrid;
    float nearGain = 1.6f;
    float wideGain = 1.2f;
    float foamGain = 1.0f;
};

// Quadtree-LOD water surface drawn in the post-opaque pass with Gerstner waves, refraction, foam, and underwater view.
class WaterSurface final : public CustomSurface {
public:
    explicit WaterSurface(WaterDesc desc);
    ~WaterSurface() override;

    const WaterDesc& GetDesc() const { return m_desc; }
    void SetLook(const WaterLook& look);
    void SetTime(double seconds) { m_time = seconds; }
    double GetTime() const { return m_time; }
    void SetStirring(const WaterStirring& stirring) { m_stirring = stirring; }
    const WaterStirring& GetStirring() const { return m_stirring; }
    const WaterWaves& GetWaves() const { return m_waves; }

    bool Covers(Vector2 position) const;
    float GetHeight(Vector2 position) const;
    Vector3 GetNormal(Vector2 position) const;
    bool IsCameraUnder() const { return m_cameraUnder; }
    std::uint32_t GetPatchCount() const { return m_lastPatches; }

    bool DrawsOverScene() const override { return true; }
    bool HasDrawsOverScene(std::uint32_t viewIndex) const override;
    void Prepare(const SurfacePrepareContext& context) override;
    void DrawLit(const SurfaceDrawContext& context) override;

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
    Vector2 ToRect(Vector2 position) const;
    Vector2 FromRect(Vector2 along) const;

    WaterDesc m_desc;
    WaterWaves m_waves;
    WaterStirring m_stirring;
    double m_time = 0.0;
    GraphicsDevice* m_device = nullptr;
    bool m_valid = true;
    bool m_cameraUnder = false;
    std::uint32_t m_lastPatches = 0;
    std::uint32_t m_patchesX = 1;
    std::uint32_t m_patchesZ = 1;
    std::uint32_t m_levels = 1;
    Vector2 m_patchSize;
    float m_waveHeight = 0.0f;
    float m_waveReach = 0.0f;
    // Quantized to 100m increments near the camera to keep shader wave phases precise without shifting every frame.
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
    std::vector<Patch> m_selected;
    Detail::SurfacePipelines m_pipelines;
};

} // namespace Spot
