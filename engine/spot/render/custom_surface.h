#pragma once

#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/pipeline.h"
#include "spot/graphics/texture.h"
#include "spot/render/camera_3d.h"

#include <array>
#include <cstdint>
#include <optional>

namespace Spot {

class GraphicsDevice;
class RenderPass;
class RenderContext;

enum class SurfacePass : std::uint8_t {
    Lit,
    Shadow,
    Depth,
};

// Called with no pass open so surfaces can run compute. Multiple shadow views may prepare before drawing; key outputs by viewIndex.
struct SurfacePrepareContext {
    GraphicsDevice& device;
    RenderContext& context;
    SurfacePass kind;
    const Camera3D& camera;
    Matrix4 viewProjection;
    std::array<Vector4, 6> planes;
    std::uint32_t viewIndex;
    bool mainView = false;
};

struct SurfaceDrawContext {
    GraphicsDevice& device;
    RenderPass& pass;
    SurfacePass kind;
    const Camera3D& camera;
    Matrix4 viewProjection;
    std::array<Vector4, 6> planes;

    std::optional<TextureFormat> colorFormat;
    std::uint32_t sampleCount;
    DepthState depth;
    std::uint32_t viewIndex = 0;
    // Populated only for DrawsOverScene() surfaces in the main view (sceneColor has mipmaps); null otherwise.
    const Texture* sceneColor = nullptr;
    const Texture* sceneDepth = nullptr;

    bool IsInView(Vector3 center, float radius) const {
        for (const Vector4& plane : planes) {
            if (plane.x * center.x + plane.y * center.y + plane.z * center.z + plane.w < -radius) {
                return false;
            }
        }
        return true;
    }
};

// Custom geometry rendered inside Renderer3D's passes with frame uniforms (b0 space1) and lighting already bound.
class CustomSurface {
public:
    virtual ~CustomSurface() = default;

    virtual void Prepare(const SurfacePrepareContext& /*context*/) {}
    // When true, DrawLit() runs in a separate post-opaque pass in the main view with sceneColor/sceneDepth bound.
    virtual bool DrawsOverScene() const { return false; }
    virtual bool HasDrawsOverScene(std::uint32_t /*viewIndex*/) const { return true; }
    virtual void DrawLit(const SurfaceDrawContext& context) = 0;
    virtual void DrawShadow(const SurfaceDrawContext& /*context*/) {}
    // Return a revision that changes when shadow geometry changes to allow local shadow caching; nullopt redraws every frame.
    virtual std::optional<std::uint64_t> GetShadowRevision() const { return std::nullopt; }
    virtual void DrawDepth(const SurfaceDrawContext& /*context*/) {}
};

} // namespace Spot
