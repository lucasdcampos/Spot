#pragma once

#include "spot/core/math/matrix.h"
#include "spot/render/camera_3d.h"
#include "spot/render/mesh.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Spot {

struct Material;

// Generational handle; stays invalid after removal even if the slot is reused.
enum class RenderObjectId : std::uint64_t { Invalid = 0 };

struct MeshLod {
    const Mesh* mesh = nullptr;
    float screenSize = 0.0f;
};

// Projected bounding-sphere height as a fraction of viewport height.
float GetScreenSize(const Camera3D& camera, const BoundingSphere& bounds);

enum class TextureSpace : std::uint8_t {
    World,
    Object,
};

struct RenderMeshDesc {
    const Mesh* mesh = nullptr;
    // Plain white when null.
    const Material* material = nullptr;
    Matrix4 transform = {};
    std::uint32_t submesh = Mesh::AllSubmeshes;
    bool castsShadows = true;
    TextureSpace textureSpace = TextureSpace::World;
    std::uint32_t layer = 0;
    // Ordered most detailed first; first null mesh terminates.
    std::array<MeshLod, 3> lods = {};
    float cullScreenSize = 0.0f;
};

struct RenderMeshLevel {
    const Mesh* mesh = nullptr;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    float minScreenSize = 0.0f;
    float maxScreenSize = 0.0f;
};

struct RenderMeshObject {
    RenderMeshDesc desc;
    BoundingSphere bounds;
    bool mirrored = false;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::array<RenderMeshLevel, 4> levels = {};
    std::uint32_t levelCount = 0;
};

// Retained-mode set of meshes drawn via Renderer3D::DrawWorld().
class RenderWorld {
public:
    RenderWorld();
    // Non-copyable because renderers cache GPU state keyed by GetId().
    RenderWorld(const RenderWorld&) = delete;
    RenderWorld& operator=(const RenderWorld&) = delete;

    RenderObjectId AddMesh(const RenderMeshDesc& desc);
    bool UpdateMesh(RenderObjectId id, const RenderMeshDesc& desc);
    bool SetTransform(RenderObjectId id, const Matrix4& transform);
    void Remove(RenderObjectId id);
    bool Contains(RenderObjectId id) const;
    const RenderMeshObject* GetMesh(RenderObjectId id) const;
    void Clear();

    std::span<const RenderMeshObject> GetMeshes() const { return m_meshes; }
    std::span<const RenderObjectId> GetMeshIds() const { return m_meshIds; }

    std::uint64_t GetId() const { return m_id; }
    std::uint64_t GetStructureVersion() const { return m_structureVersion; }
    std::uint64_t GetChangeCount() const { return m_changeCount; }
    std::span<const std::uint64_t> GetChangeStamps() const { return m_changeStamps; }

private:
    struct Slot {
        std::uint32_t dense = 0;
        std::uint32_t generation = 0;
        bool used = false;
    };

    Slot* FindSlot(RenderObjectId id);
    const Slot* FindSlot(RenderObjectId id) const;

    std::vector<RenderMeshObject> m_meshes;
    std::vector<RenderObjectId> m_meshIds;
    std::vector<std::uint64_t> m_changeStamps;
    std::uint64_t m_id;
    std::uint64_t m_structureVersion = 0;
    std::uint64_t m_changeCount = 0;
    std::vector<Slot> m_slots;
    std::vector<std::uint32_t> m_freeSlots;
};

namespace Detail {

bool MakeMeshObject(const RenderMeshDesc& desc, RenderMeshObject& object);

} // namespace Detail

} // namespace Spot
