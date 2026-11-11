#pragma once

#include "spot/graphics/compute.h"
#include "spot/render/camera_3d.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace Spot {

class GraphicsDevice;
class RenderContext;
class Sampler;

struct AutoExposureSettings {
    // Exposure multipliers, before the artist's compensation and display brightness.
    float minExposure = 0.25f;
    float maxExposure = 8.0f;
    // Adaptation rates per second: faster when entering light than when entering darkness.
    float lightAdaptation = 3.0f;
    float darkAdaptation = 1.0f;
    // The retained portion of the luminance histogram, excluding black pixels.
    float lowPercentile = 0.05f;
    float highPercentile = 0.95f;
    // 0 meters the whole image evenly; 1 gives its center up to four times the weight of its edges.
    float centerWeight = 0.75f;

    bool operator==(const AutoExposureSettings&) const = default;
};

// Meters linear HDR on the GPU, trims luminance outliers and adapts exposure in logarithmic space.
// Own one per view. The returned texture plugs into Tonemapper, without CPU readback or a frame of metering delay.
class AutoExposure {
public:
    // Null on devices without compute, or when resource creation fails.
    static std::unique_ptr<AutoExposure> Create(GraphicsDevice& device);

    // Outside any pass. Returns a 1x1 texture: exposure, metered luminance, target exposure, and history validity.
    // Completely black frames preserve history. The first valid frame and Reset() snap to their target.
    const Texture* Render(RenderContext& context, const Texture& hdr, const AutoExposureSettings& settings,
                          float deltaSeconds);
    void Reset() { m_reset = true; }
    // Resets history on view changes, teleports, large turns and projection cuts. Identity distinguishes cameras.
    void SetView(const Camera3D& camera, const void* identity = nullptr);

private:
    AutoExposure() = default;

    std::unique_ptr<ComputePipeline> m_clear;
    std::unique_ptr<ComputePipeline> m_histogram;
    std::unique_ptr<ComputePipeline> m_reduce;
    std::unique_ptr<Buffer> m_bins;
    std::unique_ptr<Sampler> m_sampler;
    std::array<std::unique_ptr<Texture>, 2> m_history;
    std::size_t m_next = 0;
    bool m_reset = true;
    std::optional<Camera3D> m_view;
    const void* m_viewIdentity = nullptr;
};

} // namespace Spot
