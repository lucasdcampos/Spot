#pragma once

#include <exception>
#include <string_view>

namespace Spot {

class Scene;
class Component;
class Entity;

// Lower orders run first; ties run in registration order.
namespace SystemOrder {

inline constexpr int Physics = -1000;
inline constexpr int Default = 0;

} // namespace SystemOrder

// Scene-wide system; hooks run after components at each update stage. Throwing faults and disables the system.
class SceneSystem {
public:
    virtual ~SceneSystem() = default;

    SceneSystem(const SceneSystem&) = delete;
    SceneSystem& operator=(const SceneSystem&) = delete;

    Scene& GetScene() const { return *m_scene; }
    int GetOrder() const { return m_order; }
    bool IsFaulted() const { return m_faulted; }

protected:
    // The scene is not bound in the constructor yet.
    explicit SceneSystem(int order = SystemOrder::Default) : m_order(order) {}

    virtual void OnComponentAdded(Component& /*component*/) {}
    virtual void OnComponentRemoved(Component& /*component*/) {}
    virtual void OnEntityLayerChanged(Entity& /*entity*/) {}
    virtual void OnEntityDestroyed(Entity& /*entity*/) {}
    // Called on source before transfer, then on destination after transfer.
    virtual void OnEntityMoved(Entity& /*entity*/, Scene& /*source*/, Scene& /*destination*/) {}

    virtual void OnBeforeFixedSteps(float /*deltaTime*/) {}
    virtual void OnFixedUpdate(float /*fixedDeltaTime*/) {}
    virtual void OnAfterFixedSteps(float /*deltaTime*/) {}
    virtual void OnUpdate(float /*deltaTime*/) {}
    virtual void OnLateUpdate(float /*deltaTime*/) {}
    virtual void OnBeforeRender() {}

private:
    friend class Scene;
    friend class UiInputSystem;

    template <typename F>
    void InvokeHook(std::string_view hook, F&& fn) {
        try {
            fn();
        } catch (...) {
            Fault(hook, std::current_exception());
        }
    }
    void Fault(std::string_view hook, const std::exception_ptr& error);

    Scene* m_scene = nullptr;
    std::string_view m_profileName;
    int m_order;
    bool m_faulted = false;
};

} // namespace Spot
