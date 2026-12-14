#pragma once

#include "spot/core/math/quaternion.h"
#include "spot/core/math/vector.h"
#include "spot/graphics/mesh_data.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Spot {

struct Heightmap;

enum class BodyId3D : std::uint32_t { Invalid = 0xffffffff };
enum class CharacterId3D : std::uint32_t { Invalid = 0xffffffff };
enum class JointId3D : std::uint32_t { Invalid = 0xffffffff };

enum class JointKind3D {
    Fixed,
    Hinge,
    Distance,
    SwingTwist,
};

// Described in world space at creation time; angles and motors are of second relative to first.
struct JointDesc3D {
    JointKind3D kind = JointKind3D::Fixed;
    // BodyId3D::Invalid anchors second to the world.
    BodyId3D first = BodyId3D::Invalid;
    BodyId3D second = BodyId3D::Invalid;
    Vector3 point = {};
    // Distance joints only.
    Vector3 secondPoint = {};
    // Hinge rotation axis / swing-twist twist axis, plus a perpendicular unit reference vector for hinge angle 0.
    Vector3 axis = {0.0f, 1.0f, 0.0f};
    Vector3 normal = {1.0f, 0.0f, 0.0f};
    // Hinges: radians, rad/s, N*m.
    bool limits = false;
    float minAngle = -3.14159265f;
    float maxAngle = 3.14159265f;
    bool motor = false;
    float motorSpeed = 0.0f;
    float motorTorque = 0.0f;
    // Distance joints: negative bounds use the initial distance; positive springFrequency (Hz) enables a spring.
    float minDistance = -1.0f;
    float maxDistance = -1.0f;
    float springFrequency = 0.0f;
    float springDamping = 0.0f;
    // Swing-twist joints: cone half-angle and twist range, in radians.
    float swingLimit = 0.0f;
    float twistMin = 0.0f;
    float twistMax = 0.0f;
};

enum class BodyMotion3D {
    Static,
    Kinematic,
    Dynamic,
};

enum class ShapeKind3D {
    Box,
    Sphere,
    Capsule,
    Mesh,        // Static and kinematic bodies only.
    ConvexHull,
    HeightField, // Static bodies only.
};

struct Shape3D {
    ShapeKind3D kind = ShapeKind3D::Box;
    Vector3 center = {};
    Vector3 halfExtents = {0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    // Half the cylinder height between capsule caps, along Y.
    float halfHeight = 0.5f;
    std::shared_ptr<const MeshData> mesh = {};
    Vector3 meshScale = {1.0f, 1.0f, 1.0f};
    std::shared_ptr<const Heightmap> heightmap = {};
    Vector3 heightFieldSize = {};

    bool operator==(const Shape3D&) const = default;
};

struct BodyDesc3D {
    BodyMotion3D motion = BodyMotion3D::Static;
    Vector3 position = {};
    Quaternion rotation = {};
    std::vector<Shape3D> shapes = {};
    int layer = 0;
    bool sensor = false;
    float friction = 0.5f;
    float restitution = 0.0f;
    float mass = 1.0f;
    float gravityScale = 1.0f;
    float linearDamping = 0.0f;
    float angularDamping = 0.05f;
    Vector3 linearVelocity = {};
    Vector3 angularVelocity = {};
    bool lockRotationX = false;
    bool lockRotationY = false;
    bool lockRotationZ = false;
    bool continuous = false;
    bool allowSleeping = true;
};

struct Contact3D {
    BodyId3D first = BodyId3D::Invalid;
    BodyId3D second = BodyId3D::Invalid;
    std::uint32_t firstShape = 0;
    std::uint32_t secondShape = 0;
    // Points from first toward second.
    Vector3 normal = {};
    std::array<Vector3, 4> points = {};
    std::uint32_t pointCount = 0;
    Vector3 relativeVelocity = {};
    float impulse = 0.0f;
    // False when kept across steps while the bodies sleep.
    bool active = false;
};

struct QueryFilter3D {
    std::uint32_t layerMask = 0xffffffffu;
    bool includeTriggers = false;
    BodyId3D ignore = BodyId3D::Invalid;
    std::array<BodyId3D, 3> ignored = {BodyId3D::Invalid, BodyId3D::Invalid, BodyId3D::Invalid};
};

struct QueryHit3D {
    BodyId3D body = BodyId3D::Invalid;
    std::uint32_t shape = 0;
    Vector3 point = {};
    Vector3 normal = {};
    float distance = 0.0f;
};

struct CharacterDesc3D {
    Vector3 position = {};
    float radius = 0.4f;
    // Total capsule height including caps.
    float height = 1.8f;
    float maxSlopeAngle = 0.785398f; // rad
    float mass = 70.0f;
    float maxStrength = 100.0f;      // N
    int layer = 0;
};

struct CharacterContact3D {
    BodyId3D body = BodyId3D::Invalid;
    std::uint32_t shape = 0;
    Vector3 point = {};
    Vector3 normal = {}; // Points toward the character.
    Vector3 velocity = {};
    bool sensor = false;
};

struct CharacterState3D {
    Vector3 position = {};
    Vector3 velocity = {};
    bool grounded = false;
    // True even on slopes steeper than maxSlopeAngle.
    bool supported = false;
    Vector3 groundNormal = {};
    Vector3 groundVelocity = {};
    BodyId3D groundBody = BodyId3D::Invalid;
};

struct Pose3D {
    Vector3 position = {};
    Quaternion rotation = {};
};

class Physics3D {
public:
    Physics3D();
    ~Physics3D();

    Physics3D(const Physics3D&) = delete;
    Physics3D& operator=(const Physics3D&) = delete;

    void SetGravity(Vector3 gravity);
    // Symmetric 32-layer collision matrix; all layers collide until called.
    void SetLayerMasks(const std::array<std::uint32_t, 32>& masks);

    BodyId3D CreateBody(const BodyDesc3D& desc);
    void DestroyBody(BodyId3D body);
    // Updates material, layer, mass, damping, gravity, locks, sweeping and sleeping; shapes, motion and sensor require a new body.
    void UpdateBody(BodyId3D body, const BodyDesc3D& desc);

    void Step(float deltaTime);
    CharacterId3D CreateCharacter(const CharacterDesc3D& desc);
    void DestroyCharacter(CharacterId3D character);
    void SetCharacterPosition(CharacterId3D character, Vector3 position);
    void MoveCharacter(CharacterId3D character, Vector3 velocity, float deltaTime, float stepHeight,
                       std::vector<CharacterContact3D>& contacts);
    CharacterState3D GetCharacterState(CharacterId3D character) const;
    BodyId3D GetCharacterBody(CharacterId3D character) const;

    JointId3D CreateJoint(const JointDesc3D& desc);
    void DestroyJoint(JointId3D joint);
    float GetJointForce(JointId3D joint, float stepTime) const;
    float GetHingeAngle(JointId3D joint) const;
    void SetHingeMotor(JointId3D joint, bool enabled, float speed, float torque);

    void GetContacts(std::vector<Contact3D>& contacts) const;

    // Queries never wake bodies; directions need not be normalized. Vector overloads replace their contents.
    bool Raycast(Vector3 origin, Vector3 direction, float maxDistance, const QueryFilter3D& filter,
                 QueryHit3D& hit) const;
    void RaycastAll(Vector3 origin, Vector3 direction, float maxDistance, const QueryFilter3D& filter,
                    std::vector<QueryHit3D>& hits) const;
    bool SphereCast(Vector3 origin, float radius, Vector3 direction, float maxDistance, const QueryFilter3D& filter,
                    QueryHit3D& hit) const;
    void OverlapSphere(Vector3 center, float radius, const QueryFilter3D& filter, std::vector<QueryHit3D>& hits) const;
    void OverlapBox(Vector3 center, Vector3 halfExtents, const Quaternion& rotation, const QueryFilter3D& filter,
                    std::vector<QueryHit3D>& hits) const;

    Pose3D GetPose(BodyId3D body) const;
    void SetPose(BodyId3D body, Pose3D pose);
    void SetPose(BodyId3D body, Vector3 position, const Quaternion& rotation) { SetPose(body, {position, rotation}); }
    void MoveKinematic(BodyId3D body, Pose3D pose, float deltaTime);
    void MoveKinematic(BodyId3D body, Vector3 position, const Quaternion& rotation, float deltaTime) {
        MoveKinematic(body, {position, rotation}, deltaTime);
    }
    bool IsAwake(BodyId3D body) const;

    Vector3 GetLinearVelocity(BodyId3D body) const;
    void SetLinearVelocity(BodyId3D body, Vector3 velocity);
    Vector3 GetAngularVelocity(BodyId3D body) const;
    void SetAngularVelocity(BodyId3D body, Vector3 velocity);
    void AddForce(BodyId3D body, Vector3 force);
    void AddImpulse(BodyId3D body, Vector3 impulse);
    void AddForceAtPosition(BodyId3D body, Vector3 force, Vector3 position);
    void AddImpulseAtPosition(BodyId3D body, Vector3 impulse, Vector3 position);
    void AddTorque(BodyId3D body, Vector3 torque);
    void WakeUp(BodyId3D body);
    void Sleep(BodyId3D body);

private:
    struct Impl;

    std::unique_ptr<Impl> m_impl;
};

} // namespace Spot
