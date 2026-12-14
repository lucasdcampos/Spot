#pragma once

#include "spot/core/math/bounds.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/render/camera_3d.h"
#include "spot/render/light_data.h"

#include <array>
#include <cstdint>

namespace Spot::Detail {

struct ShadowView {
    Matrix4 viewProjection;
    // World units for directional lights; per unit of light distance for local lights.
    float texelSize = 0.0f;
};

inline constexpr std::uint32_t MaxShadowCascades = 4;

std::array<float, MaxShadowCascades> GetCascadeEnds(float nearPlane, float shadowDistance, std::uint32_t count);

// Texel-snapped bounding-sphere cascade view to prevent shadow edge swimming; relies on depth clamping for near casters.
BoundingSphere GetCascadeBounds(const Camera3D& camera, float aspectRatio, float nearDistance, float farDistance);
ShadowView GetCascadeView(const BoundingSphere& bounds, Vector3 lightDirection, std::uint32_t mapSize);
ShadowView GetCascadeView(const Camera3D& camera, float aspectRatio, float nearDistance, float farDistance,
                          Vector3 lightDirection, std::uint32_t mapSize);

ShadowView GetSpotShadowView(const LightData& light, std::uint32_t mapSize);
// Face order: +X, -X, +Y, -Y, +Z, -Z; slightly oversized FOV so PCF stays inside the tile.
ShadowView GetPointShadowView(const LightData& light, std::uint32_t face, std::uint32_t mapSize);
ShadowView GetSkyOcclusionView(Vector3 position, float distance, std::uint32_t mapSize);

float GetLocalShadowNearPlane(float range);

class Frustum {
public:
    // ignoreNear includes casters in front of the near plane (for directional shadow views).
    explicit Frustum(const Matrix4& viewProjection, bool ignoreNear = false);

    bool Contains(Vector3 center, float radius) const;
    const std::array<Vector4, 6>& GetPlanes() const { return m_planes; }

private:
    std::array<Vector4, 6> m_planes;
    std::size_t m_planeCount;
};

// xyz = camera position; w = projection scale (negative for orthographic).
Vector4 GetLodView(const Camera3D& camera);

bool IsSphereInView(const Matrix4& viewProjection, Vector3 center, float radius, bool ignoreNear = false);

} // namespace Spot::Detail
