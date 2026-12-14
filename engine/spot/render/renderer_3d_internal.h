#pragma once

// Engine-internal: what the parts of Renderer3D share. Renderer3D's public header holds only an Impl, which owns a
// Renderer3DState and the parts that draw from it: MeshBatcher (renderer_3d_meshes.h), ShadowRenderer
// (renderer_3d_shadows.h), SkyRenderer (renderer_3d_sky.h) and WorldCuller (renderer_3d_worlds.h).

#include "spot/core/math/bounds.h"
#include "spot/core/math/color.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/buffer.h"
#include "spot/graphics/graphics_device.h"
#include "spot/graphics/render_context.h"
#include "spot/render/render_world.h"
#include "spot/render/renderer_3d.h"
#include "spot/render/shadow_views.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Spot::Detail {

// Base color, metallic-roughness, normal, occlusion, emissive.
using MaterialTextures = std::array<const Texture*, 5>;

using InstanceData = MeshInstance;

struct DrawCommand {
    const Mesh* mesh;
    MaterialTextures textures;
    Color color;
    float metallic;
    float roughness;
    float normalScale;
    float occlusionStrength;
    Color emissive;
    AlphaMode alphaMode;
    float alphaCutoff;
    bool doubleSided;
    float transmission;
    float clearcoat;
    float clearcoatRoughness;
    float detailNormalScale;
    float detailNormalSize;
    float macroVariation;
    float crownOcclusion;
    float worldTextureSize;
    TextureSpace textureSpace = TextureSpace::World;
    Matrix4 transform;
    BoundingSphere bounds;
    bool castsShadows;
    bool visible = true;
    float depth = 0.0f;
    // Material sort/batch key assigned in End().
    std::uint32_t look = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    // Negative-determinant transform; flips face culling.
    bool mirrored = false;
    std::uint32_t skinOffset = 0;
    std::uint32_t skinCount = 0;
    const Buffer* instanceBuffer = nullptr;
    std::uint32_t instanceFirst = 0;
    std::uint32_t instanceCount = 1;
    const InstanceData* instanceData = nullptr;
    const Buffer* keptInstances = nullptr;
    const Buffer* arguments = nullptr;
    std::uint32_t batch = 0;
    bool nearestFiltering = false;
    bool decal = false;
};

struct FrameUniforms {
    Matrix4 viewProjection;
    std::array<Vector4, 6> cullPlanes;
    // xyz = LOD camera position; w = projection scale (negative for orthographic).
    Vector4 lodView;
    Vector4 wind;
};

inline FrameUniforms MakeFrameUniforms(const Matrix4& viewProjection, const Camera3D& camera, Vector4 wind,
                                       bool ignoreNear = false) {
    return {viewProjection, Frustum(viewProjection, ignoreNear).GetPlanes(), GetLodView(camera), wind};
}

struct BatchUniforms {
    std::array<std::uint32_t, 4> firstInstance;
};

struct FogUniforms {
    Color color;
    Vector4 params;
    Vector4 camera;
    Color glow;
    Vector4 glowDirection;
};

FogUniforms GetFogUniforms(const std::optional<FogData>& fog, Vector3 cameraPosition);

// Inverse-transpose 3x3 for normals. Unused last column packs shader flags: [3][3] = -1 if mirrored, [3][0] = 1 for object-space UVs.
Matrix4 GetNormalMatrix(const Matrix4& m, TextureSpace textureSpace = TextureSpace::World);

inline Vector4 ToVector4(Vector3 v, float w = 0.0f) {
    return {v.x, v.y, v.z, w};
}

float GetLightRank(const LightData& light, Vector3 cameraPosition);

struct SkyLighting {
    std::optional<LightData> sun;
    std::optional<LightData> moon;
    Color moonlight;
    Color ambient;
    Color skylight;
    Color ground;
    Color bounce;
};

SkyLighting GetSkyLighting(const SkyData& sky);
void SetFogFromSky(const SkyData& sky, FogData& fog);

struct SelectedLights {
    Color ambient = Color::Black;
    std::vector<const LightData*> lights;
    std::array<float, Renderer3D::MaxLights> shadows{};
    std::array<float, Renderer3D::MaxLights> shadowTexelSizes{};
};

struct ShadowUniforms {
    std::array<Matrix4, MaxShadowCascades> cascadeViews;
    std::array<Matrix4, Renderer3D::MaxShadowTiles> tileViews;
    Vector4 cascadeEnds;
    Vector4 cascadeTexelSizes;
    // w = cascade count.
    Vector4 cameraForward;
    Vector4 cascadeLayout;
    Vector4 tileLayout;
    Matrix4 skyOcclusionView;
    Vector4 skyOcclusionParams;
};

// Cube face basis vectors: {forward, right, up} for +X, -X, +Y, -Y, +Z, -Z.
inline constexpr std::array<std::array<Vector3, 3>, 6> CubeFaces{{
    {{{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}}},
    {{{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}}},
    {{{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}}},
    {{{0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}}},
    {{{0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}}},
    {{{0.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}}},
}};

// Always reserves at least 1 element so empty storage buffers remain bindable.
template <typename T>
bool UploadStorage(GraphicsDevice& device, std::unique_ptr<Buffer>& buffer, const std::vector<T>& elements) {
    const auto size = static_cast<std::uint32_t>(std::max<std::size_t>(elements.size(), 1) * sizeof(T));
    if (!device.ReserveBuffer(buffer, BufferUsage::Storage, size)) {
        return false;
    }
    // Discarded, so views drawn earlier in the frame keep what they were drawn with.
    if (!elements.empty()) {
        device.UploadToBuffer(*buffer, elements, 0, UploadMode::Discard);
    }
    return true;
}

struct SceneTextures {
    const Texture* color;
    const Texture* depth;
};

struct Renderer3DState {
    Renderer3DState(GraphicsDevice& device, const Renderer3DConfig& config);

    bool IsValid() const { return sampler && nearestSampler && clampSampler && whiteTexture; }

    std::uint32_t PrepareSurfaces(RenderContext& renderContext, SurfacePass kind, const Matrix4& view, bool ignoreNear,
                                  bool mainView = false);
    // Draws only DrawsOverScene() surfaces when scene != nullptr, and only opaque surfaces otherwise.
    void DrawSurfaces(RenderPass& pass, SurfacePass kind, const Matrix4& view, bool ignoreNear, std::uint32_t viewIndex,
                      const SceneTextures* scene = nullptr);
    bool HasSurfacesOverScene(std::uint32_t viewIndex) const;

    GraphicsDevice* device;
    Renderer3DConfig config;
    std::unique_ptr<Sampler> sampler;
    std::unique_ptr<Sampler> nearestSampler;
    std::unique_ptr<Sampler> clampSampler;
    // Fallback for untextured materials so one shader serves both.
    std::unique_ptr<Texture> whiteTexture;
    std::unique_ptr<Buffer> instances;
    std::unique_ptr<Buffer> palettes;

    RenderContext* context = nullptr;
    RenderPassDesc target;
    Camera3D camera;
    Matrix4 viewProjection;
    Vector2 viewSize = {1.0f, 1.0f};
    float aspectRatio = 1.0f;
    // True during probe capture: uses 1 shadow cascade and shorter sky occlusion.
    bool capturing = false;
    std::optional<FogData> fog;
    Vector4 wind;
    std::vector<DrawCommand> commands;
    std::vector<Matrix4> paletteData;
    // Kept until the next Begin() for RenderCameraDepth().
    std::vector<CustomSurface*> surfaces;
    std::uint32_t surfaceViewIndex = 0;
    Renderer3DStats stats;
    std::uint64_t endCount = 0;
};

} // namespace Spot::Detail
