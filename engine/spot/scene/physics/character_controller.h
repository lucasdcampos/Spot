#pragma once

#include "spot/core/math/vector.h"
#include "spot/scene/component.h"
#include "spot/scene/entity.h"

namespace Spot {

// Kinematic Y-axis capsule controller; ignores entity scale and needs no separate Collider or Rigidbody.
class CharacterController final : public Component {
public:
    CharacterController() = default;

    float GetRadius() const { return m_radius; }
    void SetRadius(float radius);
    // Total capsule height including both caps.
    float GetHeight() const { return m_height; }
    void SetHeight(float height);
    Vector3 GetCenter() const { return m_center; }
    void SetCenter(Vector3 center);
    float GetSlopeLimit() const { return m_slopeLimit; }
    void SetSlopeLimit(float radians);
    float GetStepHeight() const { return m_stepHeight; }
    void SetStepHeight(float height);
    float GetMass() const { return m_mass; }
    void SetMass(float mass);
    float GetPushStrength() const { return m_pushStrength; }
    void SetPushStrength(float strength);

    void Move(Vector3 velocity, float deltaTime);

    bool IsGrounded() const;
    // True when feet touch ground even if steeper than slopeLimit (side walls do not count).
    bool IsSupported() const;
    Vector3 GetGroundNormal() const;
    Vector3 GetGroundVelocity() const;
    EntityId GetGround() const;
    Vector3 GetVelocity() const;

protected:
    void OnEnable() override;
    void OnDisable() override;
    void Serialize(Archive& archive) override;
    void OnValidate() override { MarkChanged(); }

private:
    friend class PhysicsWorld;

    void MarkChanged();

    float m_radius = 0.4f;
    float m_height = 1.8f;
    Vector3 m_center = {};
    float m_slopeLimit = 0.785398f;
    float m_stepHeight = 0.35f;
    float m_mass = 70.0f;
    float m_pushStrength = 200.0f;
};

} // namespace Spot
