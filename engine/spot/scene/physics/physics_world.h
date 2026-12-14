#pragma once

#include "spot/core/math/quaternion.h"
#include "spot/core/math/vector.h"
#include "spot/physics/physics_3d.h"
#include "spot/scene/contact_pairs.h"
#include "spot/scene/entity.h"
#include "spot/scene/physics/collision.h"
#include "spot/scene/physics/layer_matrix.h"
#include "spot/scene/physics/physics_debug.h"
#include "spot/scene/physics/physics_query.h"
#include "spot/scene/scene_system.h"

#include "spot/scene/scene.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Spot {

class Joint;

class PhysicsWorld final : public SceneSystem {
public:
    static constexpr Vector3 DefaultGravity = {0.0f, -9.81f, 0.0f};

    ~PhysicsWorld() override;

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    Vector3 GetGravity() const { return m_gravity; }
    void SetGravity(Vector3 gravity);

    std::size_t GetBodyCount() const;

    // Collision matrix is symmetric; out-of-range layers never collide.
    bool GetLayerCollision(int a, int b) const { return m_layers.Collides(a, b); }
    void SetLayerCollision(int a, int b, bool collides);
    std::uint32_t GetLayerMask(int layer) const { return m_layers.GetMask(layer); }
    void SetLayerMask(int layer, std::uint32_t mask);

    // Queries see the last step's poses (rebuilding dirty colliders/rigidbodies first), never wake bodies, and accept unnormalized directions.
    std::optional<RaycastHit> Raycast(Vector3 origin, Vector3 direction, float maxDistance,
                                      const QueryFilter& filter = {});
    std::vector<RaycastHit> RaycastAll(Vector3 origin, Vector3 direction, float maxDistance,
                                       const QueryFilter& filter = {});
    std::optional<RaycastHit> SphereCast(Vector3 origin, float radius, Vector3 direction, float maxDistance,
                                         const QueryFilter& filter = {});
    std::vector<OverlapHit> OverlapSphere(Vector3 center, float radius, const QueryFilter& filter = {});
    std::vector<OverlapHit> OverlapBox(Vector3 center, Vector3 size, const Quaternion& rotation = {},
                                       const QueryFilter& filter = {});

    PhysicsDebugFlags GetDebugDraw() const { return m_debugFlags; }
    void SetDebugDraw(PhysicsDebugFlags flags);

    const std::string& GetLayerName(int layer) const { return m_layerNames[static_cast<std::size_t>(layer)]; }
    void SetLayerNames(std::span<const std::string> names);
    std::optional<int> FindLayer(std::string_view name) const;

private:
    friend class CharacterController;
    friend class Collider;
    friend class HingeJoint;
    friend class Joint;
    friend class Rigidbody;
    friend class Scene;

    struct Body {
        BodyId3D id = BodyId3D::Invalid;
        BodyId3D sensor = BodyId3D::Invalid;
        BodyMotion3D motion = BodyMotion3D::Static;
        CharacterId3D character = CharacterId3D::Invalid;
        Vector3 characterCenter = {};
        float characterMass = 0.0f;
        std::vector<CharacterContact3D> characterContacts = {};
        bool characterMoved = false;
        Vector3 position = {};
        Quaternion rotation = {};
        Vector3 scale = {};
        std::vector<Shape3D> shapes = {};
        std::vector<Shape3D> sensorShapes = {};
    };

    PhysicsWorld();

    void OnComponentAdded(Component& component) override;
    void OnComponentRemoved(Component& component) override;
    void OnEntityLayerChanged(Entity& entity) override;
    void OnEntityDestroyed(Entity& entity) override;
    void OnEntityMoved(Entity& entity, Scene& source, Scene& destination) override;
    void OnFixedUpdate(float fixedDeltaTime) override;
    void OnBeforeRender() override;

    void MarkChanged(EntityId entity);
    const Body* FindMovingBody(EntityId entity);
    Physics3D& GetSimulation();
    void RebuildChanged();
    void Rebuild(EntityId entity);
    void FollowEntities();
    void FollowBodies();
    void MoveCharacter(EntityId entity, Vector3 velocity, float deltaTime);
    std::optional<CharacterState3D> GetCharacterState(EntityId entity);
    EntityId GetCharacterGround(EntityId entity);
    Body* FindCharacter(EntityId entity);
    void AddCharacterContacts();

    void MarkJointChanged(Joint& joint);
    void ForgetJoint(Joint& joint);
    JointId3D FindJoint(const Joint& joint) const;
    float GetJointForce(const Joint& joint) const;
    float GetHingeAngle(const Joint& joint) const;
    void SetHingeMotor(const Joint& joint, bool enabled, float speed, float torque);
    void ReleaseJoints(EntityId entity);
    void CreatePendingJoints();
    void BreakJoints();

    void DispatchContacts();
    void ForgetBody(BodyId3D body);

    // Created with the first body, so scenes without physics do not pay for it.
    std::unique_ptr<Physics3D> m_simulation;
    std::unordered_map<EntityId, Body> m_bodies;
    struct Owner {
        EntityId entity;
        bool sensor;
        std::vector<Collider*> colliders;
    };
    QueryFilter3D MakeQueryFilter(const QueryFilter& filter) const;
    bool PrepareQuery();
    RaycastHit MakeHit(const QueryHit3D& hit) const;
    std::vector<OverlapHit> MakeOverlapHits() const;
    std::vector<QueryHit3D> m_queryHits;
    struct DebugQuery {
        enum class Kind { Ray, Sphere, Box } kind = Kind::Ray;
        Vector3 origin = {};
        Vector3 end = {};
        Vector3 size = {};
        Quaternion rotation = {};
        float radius = 0.0f;
        std::optional<RaycastHit> hit = std::nullopt;
    };
    void RecordQuery(DebugQuery query);
    PhysicsDebugFlags m_debugFlags = PhysicsDebugFlags::None;
    std::vector<DebugQuery> m_debugQueries;
    struct JointRecord {
        JointId3D id;
        EntityId owner;
        EntityId connected;
    };
    // Joints are referred to by pointer here because they leave the moment they are disabled, before they are freed.
    std::unordered_map<const Joint*, JointRecord> m_joints;
    std::vector<Joint*> m_pendingJoints;
    std::unordered_map<BodyId3D, Owner> m_owners;
    using Touching = Detail::ContactPairs<Collision>;
    void SendContact(const Touching::Contact& contact, Detail::ContactPhase phase);

    Touching m_touching;
    std::vector<Contact3D> m_contactBuffer;
    std::unordered_set<EntityId> m_changed;
    Vector3 m_gravity = DefaultGravity;
    Detail::LayerMatrix m_layers;
    std::array<std::string, Entity::LayerCount> m_layerNames;
    float m_stepTime = Scene::DefaultFixedTimeStep;
};

} // namespace Spot
