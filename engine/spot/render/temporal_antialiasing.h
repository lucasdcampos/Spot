#pragma once

#include "spot/graphics/texture.h"
#include "spot/render/camera_3d.h"
#include "spot/render/fullscreen_pass.h"
#include "spot/render/renderer_3d.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

namespace Spot {

class GraphicsDevice;
class RenderContext;

struct TemporalAntialiasingSettings {
    // The share of the resolved image kept from earlier frames where history is valid: higher is smoother and
    // steadier, lower responds faster. Disocclusions and motion lower it per pixel.
    float historyWeight = 0.9f;
    // Restores the detail history sampling softens, from 0 to 1.
    float sharpness = 0.25f;

    bool operator==(const TemporalAntialiasingSettings&) const = default;
};

// Temporal antialiasing: jitters the camera's projection within each pixel from frame to frame and accumulates the
// frames, which resolves the edges multisampling misses, specular shimmer and alpha-tested foliage. Motion comes from
// reprojecting the camera's depth through the previous camera, so it follows the camera exactly; what moves on its own
// is caught where the previous depth disagrees, and by clipping history to the current colors around each pixel.
// Own one per view; built on FullscreenPass.
class TemporalAntialiasing {
public:
    // Null, after logging why, when its resources cannot be created.
    static std::unique_ptr<TemporalAntialiasing> Create(GraphicsDevice& device);

    // Starts a frame of the view: returns the camera to draw it through, jittered, and resets history when the view
    // changes identity, projection or size. Identity distinguishes cameras.
    Camera3D BeginFrame(const Camera3D& camera, Vector2 viewSize, const void* identity = nullptr);
    void Reset() { m_reset = true; }

    // Outside any pass, after BeginFrame(). Resolves the single-sample HDR image with the camera's depth drawn through
    // the jittered camera, both of the view's size. Returns the antialiased image, in the HDR image's format, or null
    // when it cannot; valid until the next call.
    const Texture* Render(RenderContext& context, const Texture& hdr, const Texture& depth,
                          const TemporalAntialiasingSettings& settings);

    // The last resolved frame, with the view depth of each pixel in alpha, and the camera it was drawn through, as
    // screen-space reflections read it (see Renderer3D::DrawPreviousFrame()); empty without valid history.
    std::optional<PreviousFrameData> GetPreviousFrame() const;

    // The jitter of the next frame of a view, in pixels within [-0.5, 0.5], from a Halton (2, 3) sequence.
    static Vector2 GetJitter(std::uint32_t frame);

private:
    TemporalAntialiasing() = default;

    GraphicsDevice* m_device = nullptr;
    std::unique_ptr<FullscreenPass> m_resolvePass;
    std::unique_ptr<FullscreenPass> m_sharpenPass;
    std::unique_ptr<Sampler> m_pointSampler;
    std::unique_ptr<Sampler> m_linearSampler;
    // Resolved color, and the view depth of each pixel in alpha, which the next frame compares with.
    std::array<std::unique_ptr<Texture>, 2> m_history;
    std::unique_ptr<Texture> m_sharpened;
    std::size_t m_next = 0;
    std::uint32_t m_frame = 0;
    bool m_reset = true;
    TextureFormat m_format = TextureFormat::Rgba16Float;
    Vector2 m_viewSize;
    Camera3D m_camera;
    std::optional<Camera3D> m_previous;
    const void* m_identity = nullptr;
};

} // namespace Spot
