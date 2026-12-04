#pragma once

#include "spot/core/math/vector.h"

#include <array>
#include <cstdint>

namespace Spot {

// An irradiance volume for Renderer3D::DrawIrradianceVolume(): a grid of probes across a box, each capturing the light
// that reaches its point from all around, which light the surfaces in the box in place of the sky's light from all
// around. Light bouncing off nearby surfaces tints what faces them, as a red wall reddens the floor beside it, and what
// is covered from the sky darkens, while the sky's reflections and the reflection probes' boxes, smaller and more
// precise, keep theirs. Probes behind a wall from a surface are left out by the distances each probe sees, which keeps
// light from leaking through walls thicker than the probes' spacing allows for.
//
// Renderer3D captures Renderer3DConfig::irradianceProbesPerFrame probes never captured each frame. Then it refreshes
// one probe at a time, a face a frame: those captured before the volume's version last changed, as with the time of
// day, then, when it refreshes, the one captured longest ago. Captures light what they see with the probes already captured, so light bounces once more each
// time they go round.
struct IrradianceVolumeData {
    // Tells the volume apart from others from frame to frame, so its captures are kept.
    std::uint64_t id = 0;
    // The box the probes span, from corner to corner, along the world's axes.
    Vector3 boxMin = {-10.0f, 0.0f, -10.0f};
    Vector3 boxMax = {10.0f, 6.0f, 10.0f};
    // Probes along X, Y and Z, each at least 2, at most Renderer3D::MaxIrradianceProbes in all.
    std::array<std::uint32_t, 3> counts = {8, 3, 8};
    // How far inside the box its light fades in from the sky's.
    float blendDistance = 1.0f;
    // Scales its light.
    float intensity = 1.0f;
    // Changing it captures every probe again, over the frames that follow, keeping their light until then.
    std::uint32_t version = 0;
    // Keeps capturing the probes in turn once all are up to date, so moving things change the light around them.
    bool refresh = false;
};

} // namespace Spot
