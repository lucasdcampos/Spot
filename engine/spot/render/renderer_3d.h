#pragma once

#include "spot/core/math/color.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/mesh_data.h"
#include "spot/graphics/render_context.h"
#include "spot/graphics/texture.h"
#include "spot/render/ambient_occlusion.h"
#include "spot/render/camera_3d.h"
#include "spot/render/custom_surface.h"
#include "spot/render/fog_data.h"
#include "spot/render/irradiance_volume_data.h"
#include "spot/render/light_data.h"
#include "spot/render/material.h"
#include "spot/render/mesh.h"
#include "spot/render/mesh_instance.h"
#include "spot/render/reflection_probe_data.h"
#include "spot/render/sky_data.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Spot {

class GraphicsDevice;
class Model;
class RenderWorld;
struct Material;

struct ScreenReflectionSettings {
    static constexpr std::uint32_t MaxSteps = 32;
    bool enabled = false;
    float maxRoughness = 0.45f;
    float maxDistance = 40.0f;
    // Depth hit tolerance in world units at 10m, scaled linearly with distance.
    float thickness = 0.4f;
    std::uint32_t steps = 16;

    bool operator==(const ScreenReflectionSettings&) const = default;
};

// Previous frame HDR color with view depth in alpha (as TemporalAntialiasing's history holds it); camera jitter is ignored.
struct PreviousFrameData {
    const Texture* image = nullptr;
    Camera3D camera;
};

struct Renderer3DConfig {
    TextureFilter filter = TextureFilter::Linear;
    float maxAnisotropy = 16.0f;
    // Window swapchain format when unset.
    std::optional<TextureFormat> targetFormat = std::nullopt;
    TextureFormat depthFormat = TextureFormat::Depth32Float;
    std::uint32_t sampleCount = 1;
    // Leaves light in HDR for an external tonemapper instead of tonemapping the sky inline.
    bool hdr = false;

    // Directional shadow cascade resolution; 0 disables directional shadows.
    std::uint32_t shadowMapSize = 2048;
    std::uint32_t shadowCascadeCount = 4;
    float shadowDistance = 60.0f;
    // Per-tile resolution for point/spot shadows; 0 disables local shadows.
    std::uint32_t localShadowMapSize = 512;

    // Culls RenderWorld batches on the GPU (and against last frame's Hi-Z when compute/indirect are available).
    bool gpuCulling = false;
    bool depthPrepass = true;

    AmbientOcclusionSettings ambientOcclusion = {};
    // Half-res raymarched clouds; HDR targets only (reflections still use the cloud layer).
    bool volumetricClouds = false;
    // Top-down shadow-caster depth map for sky occlusion; 0 disables it.
    std::uint32_t skyOcclusionSize = 0;
    float skyOcclusionDistance = 64.0f;
    ScreenReflectionSettings screenReflections = {};
    std::uint32_t irradianceProbesPerFrame = 1;
};

// Direction's Y is ignored; strength is in [0, 1]; time is in seconds.
struct WindData {
    Vector3 direction = {1.0f, 0.0f, 0.0f};
    float strength = 0.0f;
    float time = 0.0f;
};

struct Renderer3DStats {
    std::uint32_t irradianceProbeCaptures = 0;
    std::uint32_t drawCalls = 0;
    std::uint32_t triangleCount = 0;
    std::uint32_t shadowDrawCalls = 0;
    std::uint32_t visibleMeshes = 0;
    std::uint32_t culledMeshes = 0;
    std::uint32_t lights = 0;
    std::uint32_t pipelineChanges = 0;
    std::uint32_t materialChanges = 0;
    std::uint32_t skyLightingUpdates = 0;
    std::uint32_t reflectionProbes = 0;
    std::uint32_t reflectionProbeCaptures = 0;
};

// Queues 3D submissions between Begin() and End(), then executes shadow, depth and main passes in End().
// The pass given to Begin() must have a depth target, and no other pass may be open at End().
// Submitted meshes, models, textures, worlds, surfaces and pass targets must stay alive until End().
class Renderer3D {
public:
    static constexpr std::size_t MaxLights = 256;
    static constexpr std::size_t MaxShadowTiles = 32;
    static constexpr std::size_t MaxReflectionProbes = 16;
    static constexpr std::size_t MaxIrradianceProbes = 1024;

    explicit Renderer3D(GraphicsDevice& device, const Renderer3DConfig& config = {});
    ~Renderer3D();

    Renderer3D(const Renderer3D&) = delete;
    Renderer3D& operator=(const Renderer3D&) = delete;

    bool IsValid() const;

    void Begin(RenderContext& context, const RenderPassDesc& target, const Camera3D& camera);
    void End();
    // Call after End(), before the next Begin(). Reuses the ambient occlusion depth pass when enabled.
    const Texture* RenderCameraDepth(RenderContext& context);

    void DrawLight(const LightData& light);
    // Draws the sky and adds its sun/ambient light; replaces any earlier call this frame.
    void DrawSky(const SkyData& sky);
    void DrawFog(const FogData& fog);
    void DrawWind(const WindData& wind);
    void DrawIrradianceVolume(const IrradianceVolumeData& volume);
    void DrawPreviousFrame(const PreviousFrameData& frame);
    void DrawReflectionProbe(const ReflectionProbeData& probe);
    // Shares another renderer's captured reflection probes and irradiance volume; source must outlive use.
    void UseProbesOf(const Renderer3D* source);
    void DrawMesh(const Mesh& mesh, const Material& material, const Matrix4& transform = {}, bool castsShadows = true,
                  std::uint32_t submesh = Mesh::AllSubmeshes);
    void DrawSkinnedMesh(const Mesh& mesh, const Material& material, std::span<const Matrix4> palette,
                         const Matrix4& transform = {}, float boundsPadding = 1.0f, bool castsShadows = true,
                         std::uint32_t submesh = Mesh::AllSubmeshes);
    void DrawModel(const Model& model, const Matrix4& transform = {});
    // Opaque and cutout materials only; buffer, CPU instances and mesh must stay unchanged until End().
    void DrawMeshInstances(const Mesh& mesh, const Material& material, const MeshInstancesDesc& instances);
    void DrawWorld(const RenderWorld& world);
    // Must stay alive until End() (and RenderCameraDepth(), if called).
    void DrawSurface(CustomSurface& surface);
    // Matches Renderer3D's shadow caster pipelines for custom surfaces drawing into shadows.
    static DepthState GetShadowDepthState();
    const Camera3D& GetCamera() const;
    const Matrix4& GetViewProjection() const;
    GraphicsDevice& GetDevice() const;

    Renderer3DStats GetStats() const;

    struct Impl;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace Spot
