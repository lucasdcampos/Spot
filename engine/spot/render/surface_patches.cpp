#include "spot/render/surface_patches.h"

#include <algorithm>
#include <bit>

namespace Spot::Detail {

std::uint32_t GetPatchLevelCount(std::uint32_t patchesX, std::uint32_t patchesZ) {
    return static_cast<std::uint32_t>(std::bit_width(std::bit_ceil(std::max(patchesX, patchesZ)) - 1)) + 1;
}

bool IsBoxInView(std::span<const Vector4> planes, Vector3 low, Vector3 high) {
    // Out of view when wholly behind any of the planes: when even its corner farthest in front is behind.
    for (const Vector4& plane : planes) {
        const Vector3 farthest{plane.x >= 0.0f ? high.x : low.x, plane.y >= 0.0f ? high.y : low.y,
                               plane.z >= 0.0f ? high.z : low.z};
        if (plane.x * farthest.x + plane.y * farthest.y + plane.z * farthest.z + plane.w < 0.0f) {
            return false;
        }
    }
    return true;
}

float GetDistanceToBox(Vector3 point, Vector3 low, Vector3 high) {
    const Vector3 nearest{std::clamp(point.x, low.x, high.x), std::clamp(point.y, low.y, high.y),
                          std::clamp(point.z, low.z, high.z)};
    return Length(point - nearest);
}

const Pipeline* SurfacePipelines::Find(const Key& key) const {
    const auto found = std::ranges::find(m_pipelines, key, &std::pair<Key, std::unique_ptr<Pipeline>>::first);
    return found != m_pipelines.end() ? found->second.get() : nullptr;
}

const Pipeline* SurfacePipelines::Add(const Key& key, std::unique_ptr<Pipeline> pipeline) {
    m_pipelines.emplace_back(key, std::move(pipeline));
    return m_pipelines.back().second.get();
}

} // namespace Spot::Detail
