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

// Which of Renderer3D's passes a custom surface draws in.
enum class SurfacePass : std::uint8_t {
    // The view's pass, with the frame's lights, shadows, sky and fog bound.
    Lit,
    // A view of a light into its shadow map: only depth.
    Shadow,
    // The camera's depth alone, as Renderer3D::RenderCameraDepth() draws it for effects that read it.
    Depth,
};

// Called with no pass open, so a surface can run compute before the view reads its buffers. Several shadow views
// may be prepared before any are drawn; keep their output separate, addressed by viewIndex until DrawShadow().
struct SurfacePrepareContext {
    GraphicsDevice& device;
    RenderContext& context;
    SurfacePass kind;
    const Camera3D& camera;
    Matrix4 viewProjection;
    std::array<Vector4, 6> planes;
    // Unique within this Renderer3D::Begin()/End() and subsequent camera-depth draws; starts over at Begin().
    std::uint32_t viewIndex;
    // Whether this is the lit view of the camera the frame is seen through, rather than a light's shadow view, the
    // camera's depth or a capture of a reflection probe, which the surfaces that draw over the scene have no pass in.
    bool mainView = false;
};

// What a custom surface draws with in one of Renderer3D's passes.
struct SurfaceDrawContext {
    GraphicsDevice& device;
    RenderPass& pass;
    SurfacePass kind;
    // The camera the frame is seen through, whichever view this pass is.
    const Camera3D& camera;
    // The view this pass draws: the camera's, or a light's for shadows.
    Matrix4 viewProjection;
    // The planes of that view, normals inward, with their distance from the origin in w; see IsInView().
    std::array<Vector4, 6> planes;

    // What pipelines drawing in the pass must match. Lit passes have a color and a depth target; shadow and depth
    // passes only depth (PipelineDesc::depthOnly), and shadows clamp depth and bias it as Renderer3D's own casters do.
    std::optional<TextureFormat> colorFormat;
    std::uint32_t sampleCount;
    DepthState depth;
    // Matches the Prepare() call that preceded this view.
    std::uint32_t viewIndex = 0;
    // For surfaces that draw over the scene (see CustomSurface::DrawsOverScene()): what the frame's opaque meshes,
    // surfaces and sky drew, as it was when the pass opened, and the depth of what is opaque, one sample per pixel.
    // The color has a chain of mip levels, each a blurrier copy. Null in every other pass.
    const Texture* sceneColor = nullptr;
    const Texture* sceneDepth = nullptr;

    // Whether a sphere may show in the view, for surfaces culling their parts.
    bool IsInView(Vector3 center, float radius) const {
        for (const Vector4& plane : planes) {
            if (plane.x * center.x + plane.y * center.y + plane.z * center.z + plane.w < -radius) {
                return false;
            }
        }
        return true;
    }
};

// Geometry of a game's own, drawn by its own shaders inside Renderer3D's passes, so it is lit, shadowed and fogged as
// the engine's meshes are, casts shadows on them, and hides what is behind it from occlusion culling: terrain, water,
// or anything kept in buffers of its own. Renderer3D::DrawSurface() hands one to the frame.
//
// In the lit pass, Renderer3D has bound the view (vertex uniforms at b0 of space1, see surface_frame.hlsl) and the
// lighting (see surface_lighting.hlsl, whose ShadeOpaqueSurface() shades a point as the engine's meshes are shaded)
// before the surface draws. The surface binds its own pipeline, buffers, the textures of its own slots and its own
// uniforms; what it binds does not outlast its turn. Surfaces draw before Renderer3D's meshes and the sky, which shows
// only where nothing drawn before it wrote depth: a blended surface needs something opaque behind it.
class CustomSurface {
public:
    virtual ~CustomSurface() = default;

    virtual void Prepare(const SurfacePrepareContext& /*context*/) {}
    // Surfaces that draw over the scene have their DrawLit() called in a pass of its own, after the opaque meshes,
    // surfaces, sky and clouds, with SurfaceDrawContext::sceneColor and sceneDepth to read what is behind them: water
    // and glass that bend and tint it, soft against what they meet. The pass keeps the depth the scene wrote and its
    // color, so what they draw is tested against it, and their depth hides what is drawn after them, as particles. Only
    // the main view has this pass: probe captures and mirrors leave such surfaces out.
    virtual bool DrawsOverScene() const { return false; }
    // For those surfaces, whether the view Prepare() was last called for has anything to draw, so the frame copies the
    // scene only when something needs it.
    virtual bool HasDrawsOverScene(std::uint32_t /*viewIndex*/) const { return true; }
    virtual void DrawLit(const SurfaceDrawContext& context) = 0;
    // Each view of a shadow-casting light; surfaces that cast no shadow draw nothing.
    virtual void DrawShadow(const SurfaceDrawContext& /*context*/) {}
    // A value that changes whenever DrawShadow() would draw something else into the same light's view, so point and
    // spot light shadows that nothing changed in are kept rather than drawn again. Without one, the default, every
    // frame with the surface draws them all, as shadows that move with time or the camera must be.
    virtual std::optional<std::uint64_t> GetShadowRevision() const { return std::nullopt; }
    // The camera's depth, for effects that read it after the frame.
    virtual void DrawDepth(const SurfaceDrawContext& /*context*/) {}
};

} // namespace Spot
