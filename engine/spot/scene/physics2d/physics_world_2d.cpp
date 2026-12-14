#include "spot/scene/physics2d/physics_world_2d.h"
#include "spot/core/debug/profiler.h"
#include "spot/scene/physics2d/collision_listener_2d.h"
#include "spot/scene/transform.h"
#include <algorithm>
#include <cmath>

namespace Spot {
PhysicsWorld2D::PhysicsWorld2D() : SceneSystem(SystemOrder::Physics) {
}

void PhysicsWorld2D::SetGravity(Vector2 gravity) {
    if (!std::isfinite(gravity.x) || !std::isfinite(gravity.y)) {
        return;
    }
    m_gravity = gravity;
    m_simulation.SetGravity(gravity);
}

void PhysicsWorld2D::SetLayerCollision(int a, int b, bool collides) {
    if (m_layers.Set(a, b, collides)) {
        m_simulation.SetLayerMasks(m_layers.GetMasks());
    }
}

void PhysicsWorld2D::SetLayerMask(int layer, std::uint32_t mask) {
    if (m_layers.SetMask(layer, mask)) {
        m_simulation.SetLayerMasks(m_layers.GetMasks());
    }
}

void PhysicsWorld2D::Synchronize() {
    for (auto& [entity, body] : m_bodies) {
        body.seen = false;
    }
    GetScene().ForEachEntity([&](Entity& entity) {
        if (!entity.IsActiveInHierarchy()) {
            return;
        }
        auto* rigidbody = entity.GetComponent<Rigidbody2D>();
        if (rigidbody && !rigidbody->IsActiveAndEnabled()) {
            rigidbody = nullptr;
        }
        std::size_t stamp = static_cast<std::size_t>(entity.GetLayer());
        const auto addStamp = [&](const Component& component, std::uint64_t revision) {
            stamp ^= std::hash<ComponentId>{}(component.GetId()) + static_cast<std::size_t>(revision) + 0x9e3779b9u +
                     (stamp << 6u) + (stamp >> 2u);
        };
        if (rigidbody) {
            addStamp(*rigidbody, rigidbody->m_revision);
        }
        bool hasCollider = false;
        entity.ForEachComponent<Collider2D>([&](Collider2D& collider) {
            if (collider.IsActiveAndEnabled()) {
                hasCollider = true;
                addStamp(collider, collider.GetRevision());
            }
        });
        if (!rigidbody && !hasCollider) {
            return;
        }
        auto& transform = entity.GetTransform();
        const auto angle = transform.GetWorldRotation2D();
        const auto& matrix = transform.GetWorldMatrix();
        const Vector2 right{std::cos(angle), std::sin(angle)}, up{-right.y, right.x};
        const Vector2 scale{Dot(Vector2{matrix.columns[0].x, matrix.columns[0].y}, right),
                            Dot(Vector2{matrix.columns[1].x, matrix.columns[1].y}, up)};
        auto [found, added] = m_bodies.try_emplace(entity.GetId());
        auto& body = found->second;
        body.seen = true;
        if (!added && body.stamp == stamp && body.scale == scale) {
            return;
        }
        BodyDesc2D desc = rigidbody ? rigidbody->m_desc : BodyDesc2D{};
        const auto position = transform.GetWorldPosition();
        desc.position = {position.x, position.y};
        desc.angle = transform.GetWorldRotation2D();
        desc.layer = entity.GetLayer();
        if (body.id != BodyId2D::Invalid) {
            desc.linearVelocity = m_simulation.GetLinearVelocity(body.id);
            desc.angularVelocity = m_simulation.GetAngularVelocity(body.id);
            m_owners.erase(body.id);
            m_simulation.DestroyBody(body.id);
        }
        body.colliders.clear();
        entity.ForEachComponent<Collider2D>([&](Collider2D& collider) {
            if (collider.IsActiveAndEnabled()) {
                const auto before = desc.shapes.size();
                collider.AppendShapes(scale, desc.shapes);
                body.colliders.insert(body.colliders.end(), desc.shapes.size() - before, collider.GetId());
            }
        });
        body.id = m_simulation.CreateBody(desc);
        body.stamp = stamp;
        body.scale = scale;
        body.pose = {desc.position, desc.angle};
        body.motion = desc.motion;
        if (body.id != BodyId2D::Invalid) {
            m_owners.emplace(body.id, entity.GetId());
        }
    });
    for (auto it = m_bodies.begin(); it != m_bodies.end();) {
        if (!it->second.seen) {
            m_simulation.DestroyBody(it->second.id);
            m_owners.erase(it->second.id);
            it = m_bodies.erase(it);
        } else {
            ++it;
        }
    }
}

BodyId2D PhysicsWorld2D::FindBody(EntityId entity) {
    Synchronize();
    auto found = m_bodies.find(entity);
    return found == m_bodies.end() ? BodyId2D::Invalid : found->second.id;
}

void PhysicsWorld2D::OnFixedUpdate(float fixedDeltaTime) {
    SPOT_PROFILE_SCOPE("PhysicsWorld2D");
    Synchronize();
    for (auto& [id, body] : m_bodies) {
        auto* entity = GetScene().GetEntity(id);
        const auto& transform = entity->GetTransform();
        const auto position = transform.GetWorldPosition();
        const Pose2D pose{{position.x, position.y}, transform.GetWorldRotation2D()};
        if (body.motion == BodyMotion2D::Kinematic) {
            m_simulation.MoveKinematic(body.id, pose, fixedDeltaTime);
        } else if (pose.position != body.pose.position || pose.angle != body.pose.angle) {
            m_simulation.SetPose(body.id, pose);
        }
    }
    m_simulation.Step(fixedDeltaTime);
    for (auto& [id, body] : m_bodies) {
        body.pose = m_simulation.GetPose(body.id);
        if (body.id == BodyId2D::Invalid || body.motion != BodyMotion2D::Dynamic) {
            continue;
        }
        auto& transform = GetScene().GetEntity(id)->GetTransform();
        transform.SetWorldPosition({body.pose.position.x, body.pose.position.y, transform.GetWorldPosition().z});
        transform.SetWorldRotation(Quaternion::FromAxisAngle({0.0f, 0.0f, 1.0f}, body.pose.angle));
    }
    DispatchContacts();
}

QueryFilter2D PhysicsWorld2D::MakeFilter(const QueryFilter& filter) {
    Synchronize();
    auto found = m_bodies.find(filter.ignore);
    return {filter.layerMask, filter.includeTriggers, found == m_bodies.end() ? BodyId2D::Invalid : found->second.id};
}

std::vector<RaycastHit2D> PhysicsWorld2D::ConvertHits() {
    std::vector<RaycastHit2D> result;
    result.reserve(m_hits.size());
    for (const auto& hit : m_hits) {
        auto owner = m_owners.find(hit.body);
        if (owner == m_owners.end()) {
            continue;
        }
        auto* entity = GetScene().GetEntity(owner->second);
        auto& body = m_bodies.at(owner->second);
        Collider2D* collider = nullptr;
        if (hit.shape < body.colliders.size()) {
            entity->ForEachComponent<Collider2D>([&](Collider2D& candidate) {
                if (candidate.GetId() == body.colliders[hit.shape]) {
                    collider = &candidate;
                }
            });
        }
        result.push_back({owner->second, collider, hit.point, hit.normal, hit.distance});
    }
    return result;
}

std::vector<RaycastHit2D> PhysicsWorld2D::RaycastAll(Vector2 origin, Vector2 direction, float distance,
                                                     const QueryFilter& filter) {
    const auto native = MakeFilter(filter);
    m_simulation.RaycastAll(origin, direction, distance, native, m_hits);
    return ConvertHits();
}

std::optional<RaycastHit2D> PhysicsWorld2D::Raycast(Vector2 origin, Vector2 direction, float distance,
                                                    const QueryFilter& filter) {
    auto hits = RaycastAll(origin, direction, distance, filter);
    return hits.empty() ? std::nullopt : std::optional{hits.front()};
}

std::optional<RaycastHit2D> PhysicsWorld2D::CircleCast(Vector2 origin, float radius, Vector2 direction, float distance,
                                                       const QueryFilter& filter) {
    const auto native = MakeFilter(filter);
    m_simulation.CircleCast(origin, radius, direction, distance, native, m_hits);
    auto hits = ConvertHits();
    return hits.empty() ? std::nullopt : std::optional{hits.front()};
}

std::vector<RaycastHit2D> PhysicsWorld2D::OverlapCircle(Vector2 center, float radius, const QueryFilter& filter) {
    const auto native = MakeFilter(filter);
    m_simulation.OverlapCircle(center, radius, native, m_hits);
    return ConvertHits();
}

std::vector<RaycastHit2D> PhysicsWorld2D::OverlapBox(Vector2 center, Vector2 size, float angle,
                                                     const QueryFilter& filter) {
    const auto native = MakeFilter(filter);
    m_simulation.OverlapBox(center, size, angle, native, m_hits);
    return ConvertHits();
}

void PhysicsWorld2D::SendContact(const Touching::Contact& contact, Detail::ContactPhase phase) {
    using Detail::ContactPhase;
    for (bool first : {true, false}) {
        auto* entity = GetScene().GetEntity(first ? contact.pair.first : contact.pair.second);
        if (!entity) {
            continue;
        }
        Collision2D collision = contact.collision;
        collision.other = first ? contact.pair.second : contact.pair.first;
        if (!first) {
            collision.normal = -collision.normal;
            collision.relativeVelocity = -collision.relativeVelocity;
        }
        const TriggerContact2D trigger{collision.other, first == contact.pair.firstIsTrigger};
        entity->ForEachComponent<Component>([&](Component& component) {
            if (!component.IsActiveAndEnabled()) {
                return;
            }
            if (contact.pair.trigger) {
                if (auto* listener = dynamic_cast<TriggerListener2D*>(&component)) {
                    if (phase == ContactPhase::Enter) {
                        component.RunGuarded("OnTriggerEnter2D", [&] { listener->OnTriggerEnter2D(trigger); });
                    } else if (phase == ContactPhase::Exit) {
                        component.RunGuarded("OnTriggerExit2D", [&] { listener->OnTriggerExit2D(trigger); });
                    }
                }
                return;
            }
            if (auto* listener = dynamic_cast<CollisionListener2D*>(&component)) {
                switch (phase) {
                case ContactPhase::Enter:
                    component.RunGuarded("OnCollisionEnter2D", [&] { listener->OnCollisionEnter2D(collision); });
                    break;
                case ContactPhase::Stay:
                    component.RunGuarded("OnCollisionStay2D", [&] { listener->OnCollisionStay2D(collision); });
                    break;
                case ContactPhase::Exit:
                    component.RunGuarded("OnCollisionExit2D", [&] { listener->OnCollisionExit2D(collision); });
                    break;
                }
            }
        });
    }
}

void PhysicsWorld2D::DispatchContacts() {
    m_simulation.GetContacts(m_contacts);
    for (const auto& contact : m_contacts) {
        const auto a = m_owners.find(contact.first);
        const auto b = m_owners.find(contact.second);
        if (a == m_owners.end() || b == m_owners.end() || a->second == b->second) {
            continue;
        }
        // As the lower entity sees it.
        const bool swap = b->second < a->second;
        const Collision2D collision{.other = swap ? a->second : b->second,
                                    .points = contact.points,
                                    .pointCount = contact.pointCount,
                                    .normal = swap ? contact.normal : -contact.normal,
                                    .relativeVelocity = swap ? contact.relativeVelocity : -contact.relativeVelocity,
                                    .impulse = contact.impulse};
        m_touching.Add({swap ? b->second : a->second, swap ? a->second : b->second,
                        contact.firstTrigger || contact.secondTrigger,
                        swap ? contact.secondTrigger : contact.firstTrigger},
                       collision, contact.active);
    }
    m_touching.Finish(
        [this](const Touching::Contact& contact, Detail::ContactPhase phase) { SendContact(contact, phase); });
}
} // namespace Spot
