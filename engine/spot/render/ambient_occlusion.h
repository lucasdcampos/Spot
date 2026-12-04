#pragma once

#include "spot/graphics/texture.h"
#include "spot/render/camera_3d.h"
#include "spot/render/fullscreen_pass.h"

#include <cstdint>
#include <memory>

namespace Spot {

class GraphicsDevice;
class RenderContext;

struct AmbientOcclusionSettings {
    static constexpr std::uint32_t MaxSlices = 4;
    static constexpr std::uint32_t MaxSteps = 8;
    static constexpr std::uint32_t MaxContactSteps = 16;
    // Darkens the light from all around in the creases and corners of what the camera sees; off, surfaces are darkened
    // only by their materials' occlusion maps.
    bool enabled = false;
    // How far apart, in world units, surfaces still hide light from each other: larger darkens wide creases, smaller
    // only tight corners and where things touch.
    float radius = 0.5f;
    // How dark what is hidden gets; 0 is not at all.
    float intensity = 1.0f;
    // Horizon integration directions and radial samples per side. Higher values reduce noise at a GPU cost.
    std::uint32_t slices = 3;
    std::uint32_t steps = 4;
    // Assumed thickness of surfaces represented by a single depth layer, in world units. Restrains the broad
    // occlusion of thin foreground objects; it cannot recover hidden geometry.
    float thickness = 0.2f;
    // Short screen-space shadows supplement the selected sun's shadow map. Requires enabled ambient occlusion.
    bool contactShadows = true;
    float contactLength = 0.25f;
    float contactThickness = 0.03f;
    std::uint32_t contactSteps = 12;
    // Works out occlusion and contact shadows for every other pixel along each axis, a quarter of the pixels, then
    // brings them to every pixel by depth, for about a quarter of the cost; edges of thin things soften a little.
    bool halfResolution = false;

    bool operator==(const AmbientOcclusionSettings&) const = default;
};

// Ambient occlusion from a camera's depth: how much of the light from all around each pixel's surface the surfaces near
// it hide, which darkens creases, corners and where things touch, as light bounces less into them. It works from
// depth alone, so it reaches only what the camera sees: a surface hidden behind another hides nothing. Renderer3D
// draws it before its pass when Renderer3DConfig::ambientOcclusion says so. Built on FullscreenPass.
class AmbientOcclusion {
public:
    // Null, after logging why, when its resources cannot be created.
    static std::unique_ptr<AmbientOcclusion> Create(GraphicsDevice& device);

    // Draws the occlusion of what the depth holds, a single-sample depth texture drawn through the camera, in passes
    // of its own, so outside any render pass. Returns it, the depth's size, from 0 where all is hidden to 1 where
    // nothing is, in red; contact visibility in alpha, and the packed view normal in green/blue. Null when it cannot.
    // directionalToLight is a world-space direction, zero to omit contact shadows. Valid until the next call.
    const Texture* Render(RenderContext& context, const Texture& depth, const Camera3D& camera,
                          const AmbientOcclusionSettings& settings, Vector3 directionalToLight = {});

private:
    AmbientOcclusion() = default;

    GraphicsDevice* m_device = nullptr;
    std::unique_ptr<FullscreenPass> m_occlusionPass;
    std::unique_ptr<FullscreenPass> m_blurPass;
    std::unique_ptr<FullscreenPass> m_upsamplePass;
    std::unique_ptr<Sampler> m_sampler;
    // The occlusion, and the same blurred along one axis, which the other axis blurs back into it.
    std::unique_ptr<Texture> m_occlusion;
    std::unique_ptr<Texture> m_blurred;
    // At half resolution, the occlusion brought to the depth's size.
    std::unique_ptr<Texture> m_upsampled;
};

} // namespace Spot
