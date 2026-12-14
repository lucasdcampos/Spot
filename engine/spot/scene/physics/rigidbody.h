#pragma once

#include "spot/core/math/vector.h"
#include "spot/scene/component.h"

namespace Spot {

struct RotationLocks {
    bool x = false;
    bool y = false;
    bool z = false;

    void Serialize(Archive& archive);
    friend bool operator==(const RotationLocks&, const RotationLocks&) = default;
};

// Velocities and impulses applied before the body is created become its initial velocity; forces before creation are ignored.
class Rigidbody final : public Component {
public:
    Rigidbody() = default;

    float GetMass() const { return m_mass; }
    void SetMass(float mass);

    bool IsKinematic() const { return m_kinematic; }
    void SetKinematic(bool kinematic);

    float GetGravityScale() const { return m_gravityScale; }
    void SetGravityScale(float scale);

    float GetLinearDamping() const { return m_linearDamping; }
    void SetLinearDamping(float damping);
    float GetAngularDamping() const { return m_angularDamping; }
    void SetAngularDamping(float damping);

    Vector3 GetLinearVelocity() const;
    void SetLinearVelocity(Vector3 velocity);
    Vector3 GetAngularVelocity() const;
    void SetAngularVelocity(Vector3 velocity);

    void AddForce(Vector3 force);
    void AddImpulse(Vector3 impulse);
    void AddForceAtPosition(Vector3 force, Vector3 position);
    void AddImpulseAtPosition(Vector3 impulse, Vector3 position);
    void AddTorque(Vector3 torque);

    RotationLocks GetRotationLocks() const { return m_rotationLocks; }
    void SetRotationLocks(RotationLocks locks);

    bool IsContinuous() const { return m_continuous; }
    void SetContinuous(bool continuous);

    bool IsSleeping() const;
    void WakeUp();
    void Sleep();
    bool CanSleep() const { return m_canSleep; }
    void SetCanSleep(bool canSleep);

protected:
    void OnEnable() override;
    void OnDisable() override;
    void Serialize(Archive& archive) override;
    void OnValidate() override { MarkChanged(); }

private:
    friend class PhysicsWorld;

    void MarkChanged();

    float m_mass = 1.0f;
    bool m_kinematic = false;
    float m_gravityScale = 1.0f;
    float m_linearDamping = 0.0f;
    float m_angularDamping = 0.05f;
    RotationLocks m_rotationLocks;
    bool m_continuous = false;
    bool m_canSleep = true;
    Vector3 m_linearVelocity = {};
    Vector3 m_angularVelocity = {};
};

} // namespace Spot
