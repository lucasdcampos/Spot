#pragma once

#include "spot/core/math/bounds.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/vector.h"
#include "spot/render/mesh.h"

#include <array>
#include <cstdint>
#include <limits>
#include <span>

namespace Spot {

class Buffer;

// An instance of a mesh as the engine's mesh shaders read it, for games keeping many in buffers of their own (see
// Renderer3D::DrawMeshInstances()). Make() fills one.
struct MeshInstance {
    Matrix4 model;
    // The inverse transpose of the model matrix, with what else the shaders tell from its last column.
    Matrix4 normalMatrix;
    // Skinned instances' palettes; others keep how far they sway in the wind in the second, and the range of screen
    // sizes they show at in the last two, as floats.
    std::array<std::uint32_t, 4> skin;
    // Around the mesh in world space: center and radius.
    Vector4 bounds;

    // An instance at the transform, which must not mirror, around the mesh's bounds, shown while its screen size (see
    // GetScreenSize()) is at least minScreenSize and under maxScreenSize, as one level of detail of it is. It sways in
    // the wind (see Renderer3D::DrawWind()) by sway: how far, in meters, it bends a meter above its origin in full
    // wind, the bend growing with the square of the height, as plants do from their foot. Keep it small, a few times
    // less than the mesh is wide, as bounds do not grow with it.
    static MeshInstance Make(const Matrix4& transform, const BoundingSphere& meshBounds, float minScreenSize = 0.0f,
                             float maxScreenSize = std::numeric_limits<float>::infinity(), float sway = 0.0f);
    // Its bounds, as a sphere.
    BoundingSphere GetBounds() const { return {{bounds.x, bounds.y, bounds.z}, bounds.w}; }
};
static_assert(sizeof(MeshInstance) == 160);

// Instances of one mesh in a buffer of the game's own, which Renderer3D::DrawMeshInstances() draws with one command:
// the shaders leave out those outside each view, and outside their range of screen sizes.
struct MeshInstancesDesc {
    // Holding MeshInstances, made with BufferUsage::Storage.
    const Buffer* buffer = nullptr;
    // What the buffer holds, as shadow views cull the instances one by one on the CPU; it must stay alive and
    // unchanged until Renderer3D::End(). The instances from first on, count of them, are drawn.
    std::span<const MeshInstance> instances;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    // Around all of them, in world space.
    BoundingSphere bounds;
    bool castsShadows = true;
    std::uint32_t submesh = Mesh::AllSubmeshes;
};

} // namespace Spot
