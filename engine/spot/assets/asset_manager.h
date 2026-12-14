#pragma once

#include "spot/assets/asset_loader.h"
#include "spot/assets/asset_type.h"
#include "spot/core/ids/asset_id.h"
#include "spot/core/ids/asset_ref.h"

#include <atomic>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace Spot {

struct Skeleton;
struct AnimationClip;
struct AnimatorController;
struct SpriteAtlas;
struct ScriptSource;
struct Heightmap;
class Font;
class Mesh;
struct MeshData;
class Model;
class Sound;
class Texture;
struct Material;

template <typename T>
struct AssetTypeOf;

template <>
struct AssetTypeOf<Texture> {
    static constexpr AssetType Value = AssetType::Texture;
};

template <>
struct AssetTypeOf<Mesh> {
    static constexpr AssetType Value = AssetType::Mesh;
};

template <>
struct AssetTypeOf<MeshData> {
    static constexpr AssetType Value = AssetType::Mesh;
};

template <>
struct AssetTypeOf<Material> {
    static constexpr AssetType Value = AssetType::Material;
};

template <>
struct AssetTypeOf<Model> {
    static constexpr AssetType Value = AssetType::Model;
};

template <>
struct AssetTypeOf<Sound> {
    static constexpr AssetType Value = AssetType::Sound;
};

template <>
struct AssetTypeOf<Font> {
    static constexpr AssetType Value = AssetType::Font;
};

template <>
struct AssetTypeOf<Skeleton> {
    static constexpr AssetType Value = AssetType::Skeleton;
};

template <>
struct AssetTypeOf<AnimationClip> {
    static constexpr AssetType Value = AssetType::AnimationClip;
};

template <>
struct AssetTypeOf<AnimatorController> {
    static constexpr AssetType Value = AssetType::AnimatorController;
};

template <>
struct AssetTypeOf<SpriteAtlas> {
    static constexpr AssetType Value = AssetType::SpriteAtlas;
};

template <>
struct AssetTypeOf<ScriptSource> {
    static constexpr AssetType Value = AssetType::Script;
};

template <>
struct AssetTypeOf<Heightmap> {
    static constexpr AssetType Value = AssetType::Heightmap;
};

namespace Detail {
class AssetPak;
struct PreparedAsset;

struct AsyncLoad {
    AssetId id;
    AssetType type = AssetType::Texture;
    std::atomic<bool> prepared = false;
    std::shared_ptr<void> asset;
    bool done = false;
    std::shared_ptr<const void> result;
};

struct PreloadTask {
    std::vector<AssetId> ids;
    std::shared_ptr<const std::unordered_map<AssetId, AssetType>> types;
    std::shared_ptr<void> waves;
    std::atomic<bool> ready = false;
    std::vector<std::shared_ptr<const void>> loaded;
    std::size_t completed = 0, total = 0;
};
} // namespace Detail

template <typename T>
class AssetRequest {
public:
    AssetRequest() = default;
    explicit AssetRequest(std::shared_ptr<Detail::AsyncLoad> load) : m_load(std::move(load)) {}

    bool IsValid() const { return m_load != nullptr; }
    bool IsDone() const { return m_load && m_load->done; }
    AssetRef<T> Get() const {
        return m_load && m_load->done ? AssetRef<T>(m_load->id, std::static_pointer_cast<const T>(m_load->result))
                                      : AssetRef<T>();
    }

private:
    std::shared_ptr<Detail::AsyncLoad> m_load;
};

class AssetManager;

template <typename T>
concept LoadableAsset = requires { AssetTypeOf<T>::Value; };

class AssetManager {
public:
    explicit AssetManager(std::filesystem::path importDirectory);
    ~AssetManager();

    AssetManager(const AssetManager&) = delete;
    AssetManager& operator=(const AssetManager&) = delete;

    const std::filesystem::path& GetImportDirectory() const { return m_importDirectory; }

    void RefreshManifest();

    bool Contains(AssetId id) const { return m_entries.contains(id); }
    std::optional<AssetType> GetType(AssetId id) const;
    std::optional<AssetId> FindByPath(std::string_view path) const;
    std::vector<AssetId> GetAssetIds(AssetType type, std::string_view directory = {}) const;

    // Preserves id in the returned AssetRef even when loading fails.
    template <LoadableAsset T>
    AssetRef<T> Load(AssetId id) {
        if constexpr (std::is_same_v<T, MeshData>) {
            return AssetRef<T>(id, LoadMeshData(id));
        } else {
            return AssetRef<T>(id, std::static_pointer_cast<const T>(LoadAsset(id, AssetTypeOf<T>::Value)));
        }
    }

    template <LoadableAsset T>
        requires(!std::is_same_v<T, MeshData>)
    AssetRequest<T> LoadAsync(AssetId id) {
        return AssetRequest<T>(StartAsyncLoad(id, AssetTypeOf<T>::Value));
    }
    void Update();

    std::vector<std::shared_ptr<const void>> Preload(std::span<const AssetId> ids);
    // Do not call RefreshManifest() while a background preload is in flight.
    std::shared_ptr<Detail::PreloadTask> StartPreload(std::span<const AssetId> ids);
    static bool IsReady(const Detail::PreloadTask& task) { return task.ready.load(); }
    std::vector<std::shared_ptr<const void>> FinishPreload(Detail::PreloadTask& task);
    // Creates prepared assets on this thread within budgetMilliseconds (zero creates at most one); returns true when done.
    bool AdvancePreload(Detail::PreloadTask& task, double budgetMilliseconds = 4.0);
    bool IsLoaded(AssetId id) const;
    std::vector<std::shared_ptr<const void>> PreloadReferencedBy(std::string_view text);

    // Loads the CPU-side mesh without requiring a graphics device.
    std::shared_ptr<const MeshData> LoadMeshData(AssetId id);

    template <LoadableAsset T>
    AssetRef<T> Load(std::string_view path) {
        const auto id = FindByPath(path);
        if (!id) {
            LogUnknownPath(path);
            return {};
        }
        return Load<T>(*id);
    }

    // Evicts id from the cache so the next Load() reads disk again; existing handles stay valid.
    void Forget(AssetId id);
    std::vector<AssetId> GetDependents(std::span<const AssetId> assets) const;

    std::optional<std::vector<std::byte>> ReadImportedData(AssetId id, AssetType type) const;
    std::string_view GetPath(AssetId id) const;

    void RegisterLoader(AssetType type, AssetLoader loader);

private:
    struct Entry {
        AssetType type;
        std::string path;
        std::weak_ptr<const void> loaded;
        std::weak_ptr<const MeshData> meshData = {};
        // Retained after unload so hot-reloading a dependency still invalidates this asset.
        std::vector<AssetId> dependencies = {};
    };

    std::shared_ptr<const void> LoadAsset(AssetId id, AssetType type);
    Detail::PreparedAsset Prepare(AssetId id, AssetType type) const;
    std::shared_ptr<const void> Finish(Detail::PreparedAsset prepared);
    std::shared_ptr<const void> Keep(AssetId id, AssetType type, std::shared_ptr<const void> asset);
    void ForEachReference(const Detail::PreparedAsset& asset, const std::function<bool(AssetId)>& known,
                          const std::function<void(AssetId)>& fn) const;
    static void ForEachIdInText(std::span<const std::byte> text, const std::function<bool(AssetId)>& known,
                                const std::function<void(AssetId)>& fn);
    std::unordered_map<AssetId, AssetType> GetUnloadedTypes() const;
    std::vector<std::vector<Detail::PreparedAsset>>
    PrepareWaves(std::span<const AssetId> ids, const std::unordered_map<AssetId, AssetType>& types) const;
    std::vector<std::shared_ptr<const void>> FinishWaves(std::vector<std::vector<Detail::PreparedAsset>>& waves);
    static bool IsBuiltIn(AssetId id);
    std::shared_ptr<Detail::AsyncLoad> StartAsyncLoad(AssetId id, AssetType type);
    std::optional<std::vector<std::byte>> ReadData(AssetId id, AssetType type) const;
    std::shared_ptr<const void> Create(AssetId id, AssetType type);
    static void LogUnknownPath(std::string_view path);

    std::filesystem::path m_importDirectory;
    std::unordered_map<AssetType, AssetLoader> m_loaders;
    std::unique_ptr<Detail::AssetPak> m_pak;
    std::deque<std::shared_ptr<Detail::AsyncLoad>> m_pending;
    std::vector<std::shared_ptr<Detail::PreloadTask>> m_preloads;
    std::unordered_map<AssetId, Entry> m_entries;
    std::unordered_map<std::string, AssetId> m_paths;
};

} // namespace Spot
