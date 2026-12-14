#pragma once

#include "spot/core/math/vector.h"
#include "spot/physics/physics_3d.h"
#include "spot/scene/component.h"
#include "spot/scene/entity.h"

namespace Spot {

class Transform;

class Joint : public Component {
public:
    // EntityId::Invalid anchors to the world.
    EntityId GetConnectedEntity() const { return m_connected; }
    void SetConnectedEntity(EntityId entity);
    Vector3 GetAnchor() const { return m_anchor; }
    void SetAnchor(Vector3 anchor);
    // In newtons; 0 never breaks.
    float GetBreakForce() const { return m_breakForce; }
    void SetBreakForce(float force);
    bool IsBroken() const { return m_broken; }
    float GetForce() const;

protected:
    Joint() = default;

    void OnEnable() override;
    void OnDisable() override;
    void Serialize(Archive& archive) override;
    void OnValidate() override { MarkChanged(); }

    void MarkChanged();
    JointId3D GetJointId() const;

private:
    friend class PhysicsWorld;

    virtual void Describe(JointDesc3D& desc, const Transform& transform, const Transform* connected) const = 0;

    EntityId m_connected = EntityId::Invalid;
    Vector3 m_anchor = {};
    float m_breakForce = 0.0f;
    bool m_broken = false;
};

class FixedJoint final : public Joint {
private:
    void Describe(JointDesc3D& desc, const Transform& transform, const Transform* connected) const override;
};

class HingeJoint final : public Joint {
public:
    Vector3 GetAxis() const { return m_axis; }
    void SetAxis(Vector3 axis);
    // Radians around axis (min in [-pi, 0], max in [0, pi]).
    bool HasLimits() const { return m_limits; }
    void SetLimits(bool limits, float minAngle = 0.0f, float maxAngle = 0.0f);
    float GetMinAngle() const { return m_minAngle; }
    float GetMaxAngle() const { return m_maxAngle; }
    // Speed in rad/s, torque in N*m.
    bool HasMotor() const { return m_motor; }
    void SetMotor(bool motor, float speed = 0.0f, float maxTorque = 0.0f);
    float GetMotorSpeed() const { return m_motorSpeed; }
    float GetMotorTorque() const { return m_motorTorque; }
    float GetAngle() const;

protected:
    void Serialize(Archive& archive) override;

private:
    void Describe(JointDesc3D& desc, const Transform& transform, const Transform* connected) const override;

    Vector3 m_axis = {0.0f, 1.0f, 0.0f};
    bool m_limits = false;
    float m_minAngle = -1.5707963f;
    float m_maxAngle = 1.5707963f;
    bool m_motor = false;
    float m_motorSpeed = 0.0f;
    float m_motorTorque = 100.0f;
};

class DistanceJoint final : public Joint {
public:
    Vector3 GetConnectedAnchor() const { return m_connectedAnchor; }
    void SetConnectedAnchor(Vector3 anchor);
    // Negative maxDistance uses the initial distance.
    float GetMinDistance() const { return m_minDistance; }
    float GetMaxDistance() const { return m_maxDistance; }
    void SetDistance(float minDistance, float maxDistance);

protected:
    void Serialize(Archive& archive) override;

private:
    void Describe(JointDesc3D& desc, const Transform& transform, const Transform* connected) const override;

    Vector3 m_connectedAnchor = {};
    float m_minDistance = 0.0f;
    float m_maxDistance = -1.0f;
};

class SpringJoint final : public Joint {
public:
    Vector3 GetConnectedAnchor() const { return m_connectedAnchor; }
    void SetConnectedAnchor(Vector3 anchor);
    // Negative length uses the initial distance.
    float GetRestLength() const { return m_restLength; }
    void SetRestLength(float length);
    float GetFrequency() const { return m_frequency; }
    void SetFrequency(float hertz);
    float GetDamping() const { return m_damping; }
    void SetDamping(float damping);

protected:
    void Serialize(Archive& archive) override;

private:
    void Describe(JointDesc3D& desc, const Transform& transform, const Transform* connected) const override;

    Vector3 m_connectedAnchor = {};
    float m_restLength = -1.0f;
    float m_frequency = 2.0f;
    float m_damping = 0.5f;
};

class SwingTwistJoint final : public Joint {
public:
    Vector3 GetTwistAxis() const { return m_twistAxis; }
    void SetTwistAxis(Vector3 axis);
    // Cone half-angle in radians.
    float GetSwingLimit() const { return m_swingLimit; }
    void SetSwingLimit(float radians);
    // Twist limits in radians (min in [-pi, 0], max in [0, pi]).
    float GetTwistMin() const { return m_twistMin; }
    float GetTwistMax() const { return m_twistMax; }
    void SetTwistLimits(float minAngle, float maxAngle);

protected:
    void Serialize(Archive& archive) override;

private:
    void Describe(JointDesc3D& desc, const Transform& transform, const Transform* connected) const override;

    Vector3 m_twistAxis = {0.0f, 1.0f, 0.0f};
    float m_swingLimit = 0.785398f;
    float m_twistMin = -0.5235988f;
    float m_twistMax = 0.5235988f;
};

} // namespace Spot
