#pragma once

#include "spot/core/ids/asset_ref.h"
#include "spot/core/ids/entity_id.h"
#include "spot/scene/component.h"
#include "spot/scene/component_requirements.h"
#include "spot/scene/transform.h"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Spot {

class Prefab;
class Scene;

namespace Detail {

// While one is alive, removals asked for in the scene wait until the outermost one ends, so loops over entities and
// components never see them freed under their feet.
class DeferRemovalsScope {
public:
    explicit DeferRemovalsScope(Scene& scene);
    ~DeferRemovalsScope();

    DeferRemovalsScope(const DeferRemovalsScope&) = delete;
    DeferRemovalsScope& operator=(const DeferRemovalsScope&) = delete;

private:
    Scene& m_scene;
    bool m_outermost;
};

} // namespace Detail

class Entity {
public:
    static constexpr int LayerCount = 32;

    ~Entity() = default;

    Entity(const Entity&) = delete;
    Entity& operator=(const Entity&) = delete;

    Scene& GetScene() const { return *m_scene; }
    EntityId GetId() const { return m_id; }
    EntityId GetPrefabRootId() const { return m_prefabRoot; }
    std::uint64_t GetPrefabLocalId() const { return m_prefabLocalId; }
    const AssetRef<Prefab>& GetPrefabAsset() const { return m_prefabAsset; }
    AssetId GetPrefabAssetId() const { return m_prefabAsset.GetId(); }
    // Stable id from the loaded scene file (0 for entities created in code or from prefabs).
    std::uint64_t GetSavedId() const { return m_savedId; }

    const std::string& GetName() const { return m_name; }
    void SetName(std::string name) { m_name = std::move(name); }

    void AddTag(std::string_view tag);
    bool RemoveTag(std::string_view tag);
    bool HasTag(std::string_view tag) const;
    std::span<const std::string> GetTags() const { return m_tags; }

    // Per-entity layer [0, LayerCount - 1]; not inherited by children.
    int GetLayer() const { return m_layer; }
    void SetLayer(int layer);

    void SetActive(bool active);
    bool IsActiveSelf() const { return m_activeSelf; }
    bool IsActiveInHierarchy() const;

    void SetParent(Entity* parent, bool keepWorldPose = false);
    Entity* GetParent() const { return m_parent; }
    Entity& CreateChild(std::string name = {});
    std::vector<Entity*> GetChildren() const;
    // Visits live children without allocating; callers must not reorder the hierarchy during traversal.
    template <typename F>
    void ForEachChild(F&& fn) const {
        const Detail::DeferRemovalsScope defer(*m_scene);
        for (std::size_t i = 0; i < m_children.size(); ++i) {
            if (!m_children[i]->m_destroyed) {
                fn(*m_children[i]);
            }
        }
    }
    std::size_t GetSiblingIndex() const;
    void SetSiblingIndex(std::size_t index);
    Entity* FindChild(std::string_view name) const;
    bool IsDescendantOf(const Entity& ancestor) const;

    Transform& GetTransform() { return m_transform; }
    const Transform& GetTransform() const { return m_transform; }

    // Moves this subtree to another scene, detaching from any parent while keeping world pose.
    void MoveToScene(Scene& scene);

    // Persists this subtree across scene changes; explicit unload and shutdown still destroy it.
    void SetKeepOnSceneChange(bool keep = true) { m_keepOnSceneChange = keep; }
    bool IsKeptOnSceneChange() const { return m_keepOnSceneChange; }

    std::string SaveToString(bool expandPrefabs = false) const;

    void Destroy();
    bool IsDestroyed() const { return m_destroyed; }

    // Automatically adds missing components declared via SPOT_REQUIRE_COMPONENTS().
    template <std::derived_from<Component> T, typename... Args>
    T& AddComponent(Args&&... args) {
        Detail::DeclareComponentRequirements<T>();
        AddRequiredComponents(Detail::GetComponentTypeIndex<T>());
        auto component = std::make_unique<T>(std::forward<Args>(args)...);
        T& added = *component;
        Attach(std::move(component));
        return added;
    }

    Component& AddComponent(std::unique_ptr<Component> component, std::optional<std::size_t> index = std::nullopt);

    std::size_t GetComponentIndex(const Component& component) const;
    void MoveComponent(Component& component, std::size_t index);

    template <std::derived_from<Component> T>
    T* GetComponent() const {
        for (const auto& component : m_components) {
            if (!component->m_removed && Detail::IsComponentOf<T>(*component)) {
                return static_cast<T*>(component.get());
            }
        }
        return nullptr;
    }

    template <std::derived_from<Component> T>
    std::vector<T*> GetComponents() const {
        std::vector<T*> found;
        for (const auto& component : m_components) {
            if (!component->m_removed && Detail::IsComponentOf<T>(*component)) {
                found.push_back(static_cast<T*>(component.get()));
            }
        }
        return found;
    }

    template <std::derived_from<Component> T>
    bool HasComponent() const {
        return GetComponent<T>() != nullptr;
    }

    template <std::derived_from<Component> T>
    T* GetComponentInChildren() const {
        if (T* found = GetComponent<T>()) {
            return found;
        }
        for (const Entity* child : m_children) {
            if (!child->m_destroyed) {
                if (T* found = child->GetComponentInChildren<T>()) {
                    return found;
                }
            }
        }
        return nullptr;
    }

    template <std::derived_from<Component> T>
    T* GetComponentInParent() const {
        for (const Entity* entity = this; entity; entity = entity->m_parent) {
            if (T* found = entity->GetComponent<T>()) {
                return found;
            }
        }
        return nullptr;
    }

    // Refuses removal (logging an error) if another component requires this and it is the only instance.
    void RemoveComponent(Component& component);

    template <std::derived_from<Component> T>
    bool RemoveComponent() {
        if (T* component = GetComponent<T>()) {
            RemoveComponent(*component);
            return true;
        }
        return false;
    }

    template <std::derived_from<Component> T, typename F>
    void ForEachComponent(F&& fn) {
        const Detail::DeferRemovalsScope defer(*m_scene);
        // By index, because fn may add components.
        for (std::size_t i = 0; i < m_components.size(); ++i) {
            Component& component = *m_components[i];
            if (!component.m_removed && Detail::IsComponentOf<T>(component)) {
                fn(static_cast<T&>(component));
            }
        }
    }

private:
    friend class Component;
    friend class Scene;
    friend class Transform;
    friend struct Detail::SceneSerializer;

    Entity(Scene& scene, EntityId id, std::string name);

    void Attach(std::unique_ptr<Component> component, std::optional<std::size_t> index = std::nullopt);
    void AddRequiredComponents(Detail::ComponentTypeIndex type);
    const Component* FindDependent(const Component& required) const;
    std::vector<Entity*>& GetSiblings() const;
    void MoveSubtree(Scene& scene);
    void MarkDestroyed();
    void RefreshActivity();
    void ProcessRemovals();
    bool CanBeFreed() const;

    Scene* m_scene;
    std::size_t m_slot = 0;
    EntityId m_id;
    EntityId m_prefabRoot = EntityId::Invalid;
    std::uint64_t m_prefabLocalId = 0;
    std::uint64_t m_savedId = 0;
    AssetRef<Prefab> m_prefabAsset;
    std::string m_name;
    std::vector<std::string> m_tags;
    std::uint8_t m_layer = 0;
    Transform m_transform{*this};
    Entity* m_parent = nullptr;
    std::vector<Entity*> m_children;
    std::vector<std::unique_ptr<Component>> m_components;
    bool m_activeSelf = true;
    bool m_keepOnSceneChange = false;
    bool m_destroyed = false;
    bool m_movingScene = false;
};

template <std::derived_from<Component> T, typename... Args>
T& Component::AddComponent(Args&&... args) {
    return GetEntity().AddComponent<T>(std::forward<Args>(args)...);
}

template <std::derived_from<Component> T>
T* Component::GetComponent() const {
    return GetEntity().GetComponent<T>();
}

namespace Detail {

template <typename... Required>
std::vector<ComponentRequirement> MakeComponentRequirements(RequiredComponentList<Required...>*) {
    (DeclareComponentRequirements<Required>(), ...);
    return {
        ComponentRequirement{.type = GetComponentTypeIndex<Required>(),
                             .isPresent = [](const Entity& entity) { return entity.HasComponent<Required>(); },
                             .matches = [](const Component& component) { return IsComponentOf<Required>(component); },
                             .create = []() -> std::unique_ptr<Component> { return std::make_unique<Required>(); }}...};
}

template <typename T>
void DeclareComponentRequirements() {
    if constexpr (ComponentRequirementsAccess::Declares<T>) {
        // Declared again whenever the table lacks it, as after the type was unregistered.
        if (!FindComponentRequirements(GetComponentTypeIndex<T>())) {
            using List = ComponentRequirementsAccess::Of<T>;
            SetComponentRequirements(GetComponentTypeIndex<T>(),
                                     MakeComponentRequirements(static_cast<List*>(nullptr)));
        }
    }
}

} // namespace Detail

} // namespace Spot
