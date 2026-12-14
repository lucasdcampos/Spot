#pragma once

#include "spot/assets/heightmap.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/mesh_data.h"
#include "spot/physics/physics_3d.h"
#include "spot/scene/component.h"

namespace Spot {

class Collider : public Component {
public:
    Vector3 GetCenter() const { return m_center; }
    void SetCenter(Vector3 center);

    // Body material comes from the entity's first collider.
    float GetFriction() const { return m_friction; }
    void SetFriction(float friction);
    float GetRestitution() const { return m_restitution; }
    void SetRestitution(float restitution);

    bool IsTrigger() const { return m_trigger; }
    void SetTrigger(bool trigger);

    // Fits the shape to a local-space box (e.g. mesh bounds); returns false for non-primitive shapes.
    virtual bool FitTo(const BoundingBox& box);

protected:
    Collider() = default;

    void OnEnable() override;
    void OnDisable() override;
    void Serialize(Archive& archive) override;
    void OnValidate() override { MarkChanged(); }

    void MarkChanged();

private:
    friend class PhysicsWorld;

    virtual Shape3D GetShape(Vector3 scale) const = 0;

    Vector3 m_center = {};
    float m_friction = 0.5f;
    float m_restitution = 0.0f;
    bool m_trigger = false;
};

class BoxCollider final : public Collider {
public:
    explicit BoxCollider(Vector3 size = {1.0f, 1.0f, 1.0f}) : m_size(size) {}

    Vector3 GetSize() const { return m_size; }
    void SetSize(Vector3 size);
    bool FitTo(const BoundingBox& box) override;

protected:
    void Serialize(Archive& archive) override;

private:
    Shape3D GetShape(Vector3 scale) const override;

    Vector3 m_size;
};

class SphereCollider final : public Collider {
public:
    explicit SphereCollider(float radius = 0.5f) : m_radius(radius) {}

    float GetRadius() const { return m_radius; }
    void SetRadius(float radius);
    bool FitTo(const BoundingBox& box) override;

protected:
    void Serialize(Archive& archive) override;

private:
    Shape3D GetShape(Vector3 scale) const override;

    float m_radius;
};

class CapsuleCollider final : public Collider {
public:
    explicit CapsuleCollider(float radius = 0.5f, float height = 2.0f) : m_radius(radius), m_height(height) {}

    float GetRadius() const { return m_radius; }
    void SetRadius(float radius);
    // Total height including both caps.
    float GetHeight() const { return m_height; }
    void SetHeight(float height);
    bool FitTo(const BoundingBox& box) override;

protected:
    void Serialize(Archive& archive) override;

private:
    Shape3D GetShape(Vector3 scale) const override;

    float m_radius;
    float m_height;
};

// Dynamic rigidbodies always use a convex hull regardless of IsConvex().
class MeshCollider final : public Collider {
public:
    MeshCollider() = default;

    const AssetRef<MeshData>& GetMesh() const { return m_mesh; }
    void SetMesh(AssetRef<MeshData> mesh);
    bool IsConvex() const { return m_convex; }
    void SetConvex(bool convex);

protected:
    void Serialize(Archive& archive) override;

private:
    Shape3D GetShape(Vector3 scale) const override;

    AssetRef<MeshData> m_mesh;
    bool m_convex = false;
};

// Static only (ignored on dynamic rigidbodies); ignores entity scale and rotation to match Terrain.
class TerrainCollider final : public Collider {
public:
    TerrainCollider() = default;

    const AssetRef<Heightmap>& GetHeightmap() const { return m_heightmap; }
    void SetHeightmap(AssetRef<Heightmap> heightmap);
    Vector3 GetSize() const { return m_size; }
    void SetSize(Vector3 size);

protected:
    void Serialize(Archive& archive) override;

private:
    Shape3D GetShape(Vector3 scale) const override;

    AssetRef<Heightmap> m_heightmap;
    Vector3 m_size = {256.0f, 32.0f, 256.0f};
};

} // namespace Spot
