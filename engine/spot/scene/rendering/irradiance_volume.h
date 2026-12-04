#pragma once

#include "spot/core/math/vector.h"
#include "spot/render/irradiance_volume_data.h"
#include "spot/scene/component.h"

#include <cstdint>

namespace Spot {

// A grid of probes in a box centered on its entity, along the world's axes, that light what is in it with the light
// bouncing around it, rather than the sky's alone: color bleeding off walls and floors, and darker light under cover.
// The probes are captured over the frames after it is first drawn, and again when its entity moves, it changes, or
// Refresh() is called, as for the time of day. See IrradianceVolumeData.
class IrradianceVolume final : public Component {
public:
    IrradianceVolume();

    // The size of the box, in world units.
    Vector3 size = {20.0f, 6.0f, 20.0f};
    // Probes along X, Y and Z.
    std::uint32_t probesX = 8;
    std::uint32_t probesY = 3;
    std::uint32_t probesZ = 8;
    float blendDistance = IrradianceVolumeData{}.blendDistance;
    float intensity = IrradianceVolumeData{}.intensity;
    bool refreshContinuously = false;

    void Refresh() { ++m_version; }

    // The volume as it is now, around its entity's world position.
    IrradianceVolumeData GetVolumeData() const;

protected:
    void Serialize(Archive& archive) override;

private:
    std::uint64_t m_id;
    std::uint32_t m_version = 0;
};

} // namespace Spot
