#include "spot/scene/rendering/irradiance_volume.h"

#include "spot/core/io/archive.h"
#include "spot/scene/entity.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace Spot {

namespace {

// Volumes are told apart by an id of their own, which renderers keep their captures by.
std::atomic<std::uint64_t> s_nextId{1};

} // namespace

IrradianceVolume::IrradianceVolume() : m_id(s_nextId.fetch_add(1)) {
}

IrradianceVolumeData IrradianceVolume::GetVolumeData() const {
    const Vector3 position = GetEntity().GetTransform().GetWorldPosition();
    const Vector3 half{std::abs(size.x) * 0.5f, std::abs(size.y) * 0.5f, std::abs(size.z) * 0.5f};
    return {.id = m_id,
            .boxMin = position - half,
            .boxMax = position + half,
            .counts = {std::max(probesX, 2u), std::max(probesY, 2u), std::max(probesZ, 2u)},
            .blendDistance = blendDistance,
            .intensity = intensity,
            .version = m_version,
            .refresh = refreshContinuously};
}

void IrradianceVolume::Serialize(Archive& archive) {
    archive.Field("size", size,
                  {.min = 0.0f, .max = 10000.0f, .speed = 0.1f, .tooltip = "The box its probes span, centered on it"});
    archive.Field("probesX", probesX, {.min = 2.0f, .max = 32.0f});
    archive.Field("probesY", probesY, {.min = 2.0f, .max = 32.0f});
    archive.Field("probesZ", probesZ, {.min = 2.0f, .max = 32.0f});
    archive.Field("blendDistance", blendDistance,
                  {.min = 0.0f, .max = 100.0f, .speed = 0.05f, .tooltip = "How far inside the box its light fades in"});
    archive.Field("intensity", intensity, {.min = 0.0f, .max = 16.0f, .speed = 0.01f});
    archive.Field("refreshContinuously", refreshContinuously,
                  {.tooltip = "Keeps capturing its probes in turn, so moving things change the light around them"});
}

} // namespace Spot
