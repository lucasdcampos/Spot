#pragma once

#include "spot/core/ids/asset_ref.h"
#include "spot/scene/entity.h"
#include "spot/scene/scene_system.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <vector>

namespace Spot {

class Application;
class Scene;
class AssetManager;
class Event;
class Model;
class Prefab;
class RenderContext;

// A chunk finishes on Scene::Update(). Its root becomes null after destruction or scene clearing.
class ChunkLoad {
public:
    struct State {
        bool done = false;
        Scene* scene = nullptr;
        EntityId root = EntityId::Invalid;
    };
    ChunkLoad() = default;
    explicit ChunkLoad(std::shared_ptr<State> state) : m_state(std::move(state)) {}
    bool IsValid() const { return m_state != nullptr; }
    bool IsDone() const { return m_state && m_state->done; }
    Entity* GetRoot() const;

private:
    std::shared_ptr<State> m_state;
};

struct InstantiateOptions {
    Entity* parent = nullptr;
    std::optional<std::size_t> siblingIndex = std::nullopt;
    // Reuse saved ids when free; colliding ids get new ones.
    bool keepIds = false;
    // Keep EntityId references to entities outside the payload; false clears them to EntityId::Invalid.
    bool keepExternalReferences = false;
    // Uses the running application's asset manager when null.
    AssetManager* assets = nullptr;
    // Explicit saved-id -> target-id remap (targets must be free); unmapped entities follow keepIds.
    const std::unordered_map<EntityId, EntityId>* ids = nullptr;
    // Preserve unregistered component types as MissingComponent (for tools) instead of skipping them.
    bool keepUnknownComponents = false;
};

// Owns an entity hierarchy and drives components/systems. Removals during Update() or ForEach are deferred until
// the outermost iteration returns, though removed entities/components leave queries immediately.
class Scene {
public:
    Scene();
    virtual ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    bool IsLoaded() const { return m_loaded; }

    // While paused, Update() skips components, systems and sounds; events and rendering continue.
    void SetPaused(bool paused) { m_paused = paused; }
    bool IsPaused() const { return m_paused; }
    // Advances one frame on the next Update() while paused.
    void Step() { m_stepPending = true; }

    Entity& CreateEntity(std::string name = {});
    template <std::derived_from<Component> T, typename... Args>
    T& Spawn(Args&&... args) {
        Entity& entity = CreateEntity();
        try {
            return entity.AddComponent<T>(std::forward<Args>(args)...);
        } catch (...) {
            DestroyEntity(entity);
            throw;
        }
    }
    void DestroyEntity(Entity& entity);
    void Clear();

    template <std::derived_from<SceneSystem> T, typename... Args>
    T& AddSystem(Args&&... args) {
        // Not make_unique, so the engine's systems can keep their constructors to the scene.
        auto system = std::unique_ptr<T>(new T(std::forward<Args>(args)...));
        T& added = *system;
        AttachSystem(std::move(system));
        return added;
    }

    template <std::derived_from<SceneSystem> T>
    T* GetSystem() const {
        const auto found = m_systemsByType.find(std::type_index(typeid(T)));
        return found == m_systemsByType.end() ? nullptr : static_cast<T*>(found->second);
    }

    template <std::derived_from<SceneSystem> T, typename... Args>
    T& GetOrAddSystem(Args&&... args) {
        if (auto* system = GetSystem<T>()) {
            return *system;
        }
        return AddSystem<T>(std::forward<Args>(args)...);
    }

    static constexpr float DefaultFixedTimeStep = 1.0f / 60.0f;
    // Caps fixed steps per Update() to prevent a spiral of death on slow frames.
    static constexpr int MaxFixedStepsPerUpdate = 8;
    float GetFixedTimeStep() const { return m_fixedTimeStep; }
    void SetFixedTimeStep(float seconds);
    float GetFixedTimeLeft() const { return m_fixedTimeLeft; }

    Entity* GetEntity(EntityId id) const;
    // Includes inactive entities, excludes destroyed ones; single-result queries return the oldest match.
    Entity* FindEntity(std::string_view name) const;
    Entity* FindEntityWithTag(std::string_view tag) const;
    std::vector<Entity*> FindEntitiesWithTag(std::string_view tag) const;
    std::vector<Entity*> GetRootEntities() const;
    std::size_t GetEntityCount() const;
    std::uint64_t GetUpdateCount() const { return m_updateCount; }
    AssetId GetSourceAsset() const { return m_sourceAsset; }
    void SetSourceAsset(AssetId id) { m_sourceAsset = id; }

    std::string SaveToString(bool expandPrefabs = false) const;
    bool SaveToFile(const std::filesystem::path& path) const;
    bool LoadFromString(std::string_view text, AssetManager* assets = nullptr);
    bool LoadFromFile(const std::filesystem::path& path, AssetManager* assets = nullptr);

    std::vector<Entity*> Instantiate(std::string_view text, const InstantiateOptions& options = {});
    // Loads a scene asset on workers and spawns it under a new root on Update(); assets must outlive this scene.
    ChunkLoad LoadChunkAsync(AssetManager& assets, AssetId scene);
    void FinishChunkLoads();

    Entity& Instantiate(const Model& model, std::string name = {});
    Entity* Instantiate(const AssetRef<Prefab>& prefab, const InstantiateOptions& options = {});
    std::string SaveEntitiesToString(std::span<Entity* const> entities, bool expandPrefabs = false) const;

    // First added component matching T on any live entity (active or not).
    template <std::derived_from<Component> T>
    T* FindComponent() const {
        Component* first = nullptr;
        for (const TypeList& list : m_componentsByType) {
            for (Component* component : list.components) {
                if (!component) {
                    continue;
                }
                if (!Detail::IsComponentOf<T>(*component)) {
                    break;
                }
                if (!component->m_removed && !component->m_entity->IsDestroyed()) {
                    if (!first || component->m_sequence < first->m_sequence) {
                        first = component;
                    }
                    break;
                }
            }
        }
        return static_cast<T*>(first);
    }

    // Runs OnStart/OnEnable, fixed steps (components then systems), OnUpdate, and OnLateUpdate.
    void Update(float deltaTime);
    // Starts pending components within budgetMilliseconds without advancing simulation; returns true when all started.
    bool Warmup(double budgetMilliseconds = 4.0);

    void PrepareToRender();

    // Increments on hierarchy, layer, enabled/active, or entity/component membership changes.
    std::uint64_t GetStructureVersion() const { return m_structureVersion; }
    void TrackChanges();
    // Moves recorded dirty entities into entities; returns false on overflow (caller must rescan all).
    bool TakeChangedEntities(std::vector<EntityId>& entities);

    // Visits all live entities (active or not) in creation order.
    template <typename F>
    void ForEachEntity(F&& fn) {
        const Detail::DeferRemovalsScope defer(*this);
        // By index, because fn may create entities.
        for (std::size_t i = 0; i < m_entities.size(); ++i) {
            if (IsAlive(m_entities[i])) {
                fn(*m_entities[i]);
            }
        }
    }

    // Visits enabled components matching T on active entities in add order (including not-yet-started components).
    template <std::derived_from<Component> T, typename F>
    void ForEachComponent(F&& fn) {
        const Detail::DeferRemovalsScope defer(*this);
        // The ends are taken now, so components that fn adds wait for the next call. Lists are found by type each time,
        // since fn adding the first component of a type can move them.
        struct Cursor {
            std::size_t type;
            std::size_t next;
            std::size_t end;
            std::uint64_t sequence = 0;
        };
        const auto at = [this](const Cursor& cursor, std::size_t i) {
            return m_componentsByType[cursor.type].components[i];
        };
        // Most queries span a few types, whose cursors fit here; only broad base types allocate.
        Cursor inlineCursors[8];
        std::vector<Cursor> manyCursors;
        std::size_t count = 0;
        for (std::size_t type = 0; type < m_componentsByType.size(); ++type) {
            const std::vector<Component*>& list = m_componentsByType[type].components;
            const auto found = std::ranges::find_if(list, [](const Component* c) { return c != nullptr; });
            if (found == list.end() || !Detail::IsComponentOf<T>(**found)) {
                continue;
            }
            const Cursor cursor{type, static_cast<std::size_t>(found - list.begin()), list.size(),
                                (*found)->m_sequence};
            if (count == std::size(inlineCursors)) {
                manyCursors.assign(inlineCursors, inlineCursors + count);
            }
            if (count < std::size(inlineCursors)) {
                inlineCursors[count] = cursor;
            } else {
                manyCursors.push_back(cursor);
            }
            ++count;
        }
        const std::span<Cursor> cursors = count <= std::size(inlineCursors) ? std::span<Cursor>(inlineCursors, count)
                                                                            : std::span<Cursor>(manyCursors);
        if (cursors.size() == 1) {
            const Cursor& only = cursors[0];
            for (std::size_t i = only.next; i < only.end; ++i) {
                if (Component* component = at(only, i); component && IsIncluded(*component)) {
                    fn(static_cast<T&>(*component));
                }
            }
            return;
        }
        // Several types: their lists are merged by when each component was added, the earliest next component on top
        // of a heap. Each cursor keeps the sequence it was ordered by, so a callback removing the component it points
        // at leaves the heap whole.
        const auto later = [](const Cursor& a, const Cursor& b) { return a.sequence > b.sequence; };
        auto end = cursors.end();
        std::make_heap(cursors.begin(), end, later);
        while (end != cursors.begin()) {
            std::pop_heap(cursors.begin(), end, later);
            Cursor& cursor = *(end - 1);
            Component* component = at(cursor, cursor.next++);
            while (cursor.next < cursor.end && !at(cursor, cursor.next)) {
                ++cursor.next;
            }
            if (cursor.next < cursor.end) {
                cursor.sequence = at(cursor, cursor.next)->m_sequence;
                std::push_heap(cursors.begin(), end, later);
            } else {
                --end;
            }
            if (component && IsIncluded(*component)) {
                fn(static_cast<T&>(*component));
            }
        }
    }

protected:
    virtual void OnLoad() {}
    virtual void OnUnload() {}
    virtual void OnUpdate(float /*deltaTime*/) {}
    virtual void OnEvent(const Event&) {}
    virtual void OnRender(RenderContext&) {}

private:
    friend class Application;
    friend class Component;
    friend class Entity;
    friend class Transform;
    friend class Detail::DeferRemovalsScope;
    friend struct Detail::SceneSerializer;

    static bool IsAlive(const std::unique_ptr<Entity>& entity);
    void MarkEntityChanged(const Entity& entity);
    void MarkStructureChanged() { ++m_structureVersion; }
    void NotifyComponentAdded(Component& component);
    void NotifyComponentRemoved(Component& component);
    void NotifyEntityLayerChanged(Entity& entity);
    void NotifyEntityDestroyed(Entity& entity);
    void NotifyEntityMoved(Entity& entity, Scene& source, Scene& destination);
    template <typename F>
    void NotifySystems(std::string_view hook, F&& fn);

    struct PendingChunk;
    std::vector<std::shared_ptr<PendingChunk>> m_chunkLoads;
    std::vector<std::weak_ptr<ChunkLoad::State>> m_chunkStates;
    void CancelChunkLoads();

    std::uint64_t m_structureVersion = 0;
    bool m_trackingChanges = false;
    bool m_changesOverflowed = false;
    std::vector<EntityId> m_changedEntities;
    static bool IsIncluded(const Component& component);
    enum class HookList { Start, FixedUpdate, Update, LateUpdate, Scheduled, Count };
    struct ComponentList {
        std::vector<Component*> components;
        std::size_t emptySlots = 0;
    };
    void AddToList(HookList list, Component& component);
    void RemoveFromList(HookList list, Component& component);
    void CompactHookLists();
    bool StartComponents(double budgetMilliseconds = -1.0);
    template <typename F>
    void RunHook(HookList list, Detail::ComponentHook hook, std::string_view name, F&& call);
    void ScheduleComponent(Component& component) { AddToList(HookList::Scheduled, component); }

    void ListComponent(Component& component);
    void UnlistComponent(Component& component);
    void CompactComponentLists();
    Entity& CreateEntityWithId(EntityId id, std::string name);
    std::unique_ptr<Entity> Release(Entity& entity);
    void Adopt(std::unique_ptr<Entity> entity, bool moved = false);
    void AddRemovalCandidate(Entity& entity);
    void RemoveRoot(const Entity& entity);
    void CompactSlots();
    void ProcessRemovals();
    void AttachSystem(std::unique_ptr<SceneSystem> system);
    template <typename F>
    void RunSystems(std::string_view hook, std::string_view profileName, F&& fn);

    // First, so they are destroyed last and components can reach them until the end.
    std::vector<std::unique_ptr<SceneSystem>> m_systems;
    std::vector<std::unique_ptr<SceneSystem>> m_pendingSystems;
    std::unordered_map<std::type_index, SceneSystem*> m_systemsByType;
    std::vector<std::unique_ptr<Entity>> m_entities;
    std::size_t m_emptySlots = 0;
    std::size_t m_liveCount = 0;
    std::vector<Entity*> m_removalCandidates;
    struct TypeList {
        std::vector<Component*> components;
        std::size_t emptySlots = 0;
    };
    std::vector<TypeList> m_componentsByType;
    std::array<ComponentList, static_cast<std::size_t>(HookList::Count)> m_hookLists;
    std::uint64_t m_nextComponentSequence = 1;
    std::unordered_map<EntityId, Entity*> m_entitiesById;
    std::vector<Entity*> m_roots;
    bool m_loaded = false;
    bool m_paused = false;
    bool m_stepPending = false;
    bool m_deferRemovals = false;
    bool m_hasPendingRemovals = false;
    bool m_runningSystems = false;
    float m_fixedTimeStep = DefaultFixedTimeStep;
    float m_fixedTimeLeft = 0.0f;
    std::uint64_t m_updateCount = 0;
    AssetId m_sourceAsset;
};

} // namespace Spot
