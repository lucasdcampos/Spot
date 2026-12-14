#pragma once

#include "spot/core/ids/asset_id.h"
#include "spot/core/math/vector.h"
#include "spot/scene/component_type.h"
#include "spot/scene/task.h"
#include "spot/scene/timer.h"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string_view>
#include <type_traits>

namespace Spot {

// Entity-scoped 128-bit identity (same representation as AssetId, not an asset).
using ComponentId = AssetId;

class Archive;
class Entity;
class Scene;
class Transform;

namespace Detail {
struct SceneSerializer;

template <typename T>
bool IsComponentOf(const Component& component);
} // namespace Detail

// Base class for entity behavior. The entity is not bound in the constructor; use OnStart().
// A hook that throws faults the component (keeps it inactive until reload, still firing OnDisable/OnDestroy).
class Component {
public:
    virtual ~Component();

    Component(const Component&) = delete;
    Component& operator=(const Component&) = delete;

    Entity& GetEntity() const { return *m_entity; }
    Scene& GetScene() const;
    Transform& GetTransform() const;
    template <std::derived_from<Component> T, typename... Args>
    T& AddComponent(Args&&... args);
    template <std::derived_from<Component> T>
    T* GetComponent() const;
    void Destroy();
    ComponentId GetId() const { return m_id; }

    bool HasStarted() const { return m_started; }
    bool IsEnabled() const { return m_enabled; }
    void SetEnabled(bool enabled);
    bool IsActiveAndEnabled() const;
    bool IsFaulted() const { return m_faulted; }

    InvokeId Invoke(float delay, std::function<void()> callback);
    InvokeId InvokeRepeating(float delay, float interval, std::function<void()> callback);
    bool CancelInvoke(InvokeId id);
    void CancelInvokes();
    bool IsInvokePending(InvokeId id) const;
    float GetInvokeTimeLeft(InvokeId id) const;
    TaskId StartCoroutine(Task task);
    bool CancelCoroutine(TaskId id);
    void CancelCoroutines();
    bool IsCoroutineRunning(TaskId id) const;

    // Runs external work under this component's exception fault boundary; returns false if it threw.
    bool RunGuarded(std::string_view hook, const std::function<void()>& work) { return InvokeHook(hook, work); }

protected:
    Component();

    virtual void OnStart() {}
    virtual void OnEnable() {}
    virtual void OnDisable() {}
    // The scene skips these for types that keep Component's own: the first call marks the type. An
    // override has no reason to call them, and must not, or its type would be skipped.
    virtual void OnFixedUpdate(float /*fixedDeltaTime*/) {
        Detail::MarkComponentHookUnused(m_typeIndex, Detail::ComponentHook::FixedUpdate);
    }
    virtual void OnUpdate(float /*deltaTime*/) {
        Detail::MarkComponentHookUnused(m_typeIndex, Detail::ComponentHook::Update);
    }
    virtual void OnLateUpdate(float /*deltaTime*/) {
        Detail::MarkComponentHookUnused(m_typeIndex, Detail::ComponentHook::LateUpdate);
    }
    virtual void OnDestroy() {}

    virtual void Serialize(Archive& /*archive*/) {}
    virtual void OnValidate() {}
    void MarkChanged();

private:
    friend class Entity;
    friend class Scene;
    friend struct Detail::SceneSerializer;
    template <typename T>
    friend bool Detail::IsComponentOf(const Component& component);

    void RefreshActivity();
    TimerQueue* GetTimers();
    void UpdateInvokes(float deltaTime);
    void UpdateCoroutines(float deltaTime);

    template <typename F>
    bool InvokeHook(std::string_view hook, F&& fn) {
        try {
            fn();
            return true;
        } catch (...) {
            Fault(hook, std::current_exception());
            return false;
        }
    }
    void Fault(std::string_view hook, const std::exception_ptr& error);

    Entity* m_entity = nullptr;
    Detail::ComponentTypeIndex m_typeIndex = 0;
    std::size_t m_typeSlot = 0;
    std::uint64_t m_sequence = 0;
    bool m_listed = false;
    std::array<std::size_t, 5> m_hookSlots = {NotInList, NotInList, NotInList, NotInList, NotInList};
    static constexpr std::size_t NotInList = static_cast<std::size_t>(-1);
    ComponentId m_id = ComponentId::Generate();
    std::unique_ptr<TimerQueue> m_timers;
    std::unique_ptr<TaskScheduler> m_tasks;
    bool m_enabled = true;
    bool m_started = false;
    bool m_active = false;
    bool m_removed = false;
    bool m_faulted = false;
};

template <typename T>
bool Detail::IsComponentOf(const Component& component) {
    if constexpr (std::is_same_v<std::remove_cv_t<T>, Component>) {
        return true;
    } else {
        const ComponentTypeIndex queried = GetComponentTypeIndex<std::remove_cv_t<T>>();
        if (component.m_typeIndex == queried) {
            return true;
        }
        signed char& related = GetComponentTypeRelation(component.m_typeIndex, queried);
        if (related < 0) {
            related = dynamic_cast<const T*>(&component) != nullptr ? 1 : 0;
        }
        return related == 1;
    }
}

} // namespace Spot
