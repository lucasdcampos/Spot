#include "spot/scene/physics/joint_break_listener.h"
#include "spot/scene/physics/physics_world.h"

#include "spot/scene/physics/joint.h"
#include "spot/scene/scene.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace Spot {

namespace {

// Joints are kept in a map whose order changes from run to run, so what is taken from it goes in the order of the
// joints' entities, and of the joints on one entity, to keep runs reproducible.
void SortJoints(std::vector<Joint*>& joints) {
    std::ranges::sort(joints, {},
                      [](const Joint* joint) { return std::pair(joint->GetEntity().GetId(), joint->GetId()); });
}

} // namespace

void PhysicsWorld::MarkJointChanged(Joint& joint) {
    ForgetJoint(joint);
    if (joint.IsActiveAndEnabled()) {
        m_pendingJoints.push_back(&joint);
    }
}

void PhysicsWorld::ForgetJoint(Joint& joint) {
    std::erase(m_pendingJoints, &joint);
    if (const auto found = m_joints.find(&joint); found != m_joints.end()) {
        m_simulation->DestroyJoint(found->second.id);
        m_joints.erase(found);
    }
}

JointId3D PhysicsWorld::FindJoint(const Joint& joint) const {
    const auto found = m_joints.find(&joint);
    return found != m_joints.end() ? found->second.id : JointId3D::Invalid;
}

float PhysicsWorld::GetJointForce(const Joint& joint) const {
    const JointId3D id = FindJoint(joint);
    return id != JointId3D::Invalid ? m_simulation->GetJointForce(id, m_stepTime) : 0.0f;
}

float PhysicsWorld::GetHingeAngle(const Joint& joint) const {
    const JointId3D id = FindJoint(joint);
    return id != JointId3D::Invalid ? m_simulation->GetHingeAngle(id) : 0.0f;
}

void PhysicsWorld::SetHingeMotor(const Joint& joint, bool enabled, float speed, float torque) {
    if (const JointId3D id = FindJoint(joint); id != JointId3D::Invalid) {
        m_simulation->SetHingeMotor(id, enabled, speed, torque);
    }
}

void PhysicsWorld::ReleaseJoints(EntityId entity) {
    std::vector<Joint*> released;
    for (auto it = m_joints.begin(); it != m_joints.end();) {
        if (it->second.owner == entity || it->second.connected == entity) {
            m_simulation->DestroyJoint(it->second.id);
            released.push_back(const_cast<Joint*>(it->first));
            it = m_joints.erase(it);
        } else {
            ++it;
        }
    }
    SortJoints(released);
    m_pendingJoints.insert(m_pendingJoints.end(), released.begin(), released.end());
}

void PhysicsWorld::CreatePendingJoints() {
    std::erase_if(m_pendingJoints, [this](Joint* joint) {
        const EntityId owner = joint->GetEntity().GetId();
        const auto ownerBody = m_bodies.find(owner);
        if (ownerBody == m_bodies.end() || ownerBody->second.id == BodyId3D::Invalid) {
            // It waits for its entity's body.
            return false;
        }
        // The entity's body is the second, so angles and motors are its own, relative to what it is joined to.
        JointDesc3D desc{.second = ownerBody->second.id};
        const Transform* connected = nullptr;
        bool connectedMoves = false;
        if (joint->m_connected != EntityId::Invalid) {
            const auto connectedBody = m_bodies.find(joint->m_connected);
            const Entity* entity = GetScene().GetEntity(joint->m_connected);
            if (!entity || connectedBody == m_bodies.end() || connectedBody->second.id == BodyId3D::Invalid ||
                joint->m_connected == owner) {
                // It waits for the other entity's body.
                return false;
            }
            desc.first = connectedBody->second.id;
            connected = &entity->GetTransform();
            connectedMoves = connectedBody->second.motion != BodyMotion3D::Static;
        }
        if (ownerBody->second.motion == BodyMotion3D::Static && !connectedMoves) {
            // Nothing it joins can move, so it has nothing to do.
            return true;
        }
        joint->Describe(desc, joint->GetEntity().GetTransform(), connected);
        const JointId3D id = m_simulation->CreateJoint(desc);
        if (id != JointId3D::Invalid) {
            m_joints.emplace(joint, JointRecord{id, owner, joint->m_connected});
        }
        return true;
    });
}

void PhysicsWorld::BreakJoints() {
    std::vector<Joint*> broken;
    for (const auto& [joint, record] : m_joints) {
        if (joint->m_breakForce > 0.0f && m_simulation->GetJointForce(record.id, m_stepTime) > joint->m_breakForce) {
            broken.push_back(const_cast<Joint*>(joint));
        }
    }
    SortJoints(broken);
    for (Joint* joint : broken) {
        ForgetJoint(*joint);
        // Enabling it again mends it.
        joint->m_broken = true;
        joint->SetEnabled(false);
        joint->GetEntity().ForEachComponent<Component>([joint](Component& component) {
            if (component.IsActiveAndEnabled()) {
                if (auto* listener = dynamic_cast<JointBreakListener*>(&component)) {
                    component.RunGuarded("OnJointBreak", [&] { listener->OnJointBreak(*joint); });
                }
            }
        });
    }
}

} // namespace Spot
