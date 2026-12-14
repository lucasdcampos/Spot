#pragma once

#include "spot/assets/asset_type.h"
#include "spot/core/ids/asset_id.h"
#include "spot/import/asset_meta.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Spot {

struct AssetInfo {
    AssetId id;
    AssetType type = AssetType::Texture;
    std::string path;
    // Sub-asset name within its file; empty for the file's primary asset.
    std::string name;
    AssetId parent;
};

// Scans source assets (with .meta sidecars) and incrementally imports them into the import directory and manifest.
class AssetDatabase {
public:
    AssetDatabase(std::filesystem::path sourceDirectory, std::filesystem::path importDirectory);

    AssetDatabase(const AssetDatabase&) = delete;
    AssetDatabase& operator=(const AssetDatabase&) = delete;

    const std::filesystem::path& GetSourceDirectory() const { return m_sourceDirectory; }
    const std::filesystem::path& GetImportDirectory() const { return m_importDirectory; }

    using ImportObserver = std::function<void(std::string_view path, std::size_t index, std::size_t count)>;

    std::size_t Refresh(const ImportObserver& observer = {});
    bool Reimport(AssetId id);
    // Assets (including sub-assets) reimported or removed by the last Refresh() or Reimport().
    std::span<const AssetId> GetChanged() const { return m_changed; }

    std::span<const AssetInfo> GetAssets() const { return m_assets; }
    const AssetInfo* Find(AssetId id) const;
    // Accepts "path/to/file" or "path/to/file#SubAssetName".
    std::optional<AssetId> FindByPath(std::string_view path) const;

    // Returns null for sub-assets and unknown ids.
    AssetMeta* GetMeta(AssetId id);
    const AssetMeta* GetMeta(AssetId id) const;
    bool SaveMeta(AssetId id) const;

    // Source file operations take '/' paths relative to sourceDirectory and move/delete .meta sidecars; call Refresh() after.
    bool CreateFolder(std::string_view path);
    bool Move(std::string_view from, std::string_view to);
    bool Delete(std::string_view path);
    bool Duplicate(std::string_view from, std::string_view to);
    std::vector<std::string> CopyIn(std::span<const std::filesystem::path> files, std::string_view folder);
    std::string GetFreePath(std::string_view path) const;

    std::optional<AssetId> ExtractMaterial(AssetId material, std::string_view path);
    std::vector<AssetId> ExtractMaterials(AssetId model, std::string_view folder);
    std::size_t RemapMaterialsByName(AssetId model);
    std::vector<std::string> ExtractTextures(AssetId model, std::string_view folder);

private:
    struct Source {
        std::filesystem::path path;
        std::string relativePath;
        AssetMeta meta;
    };

    bool Scan();
    std::size_t Import(const AssetId* forced, const ImportObserver& observer = {});
    std::uint64_t HashSource(const Source& source, const std::vector<std::string>& dependencies,
                             std::uint32_t importerVersion) const;
    // Fast stat-based stamp (size + mtime) used to skip content hashing when nothing changed.
    struct Stamp {
        std::uint64_t value = 0;
        std::filesystem::file_time_type newest;
    };
    Stamp StampSource(const Source& source, const std::vector<std::string>& dependencies,
                      std::uint32_t importerVersion) const;
    std::optional<AssetId> WriteExtractedMaterial(AssetId material, std::string_view path);
    std::optional<std::filesystem::path> Resolve(std::string_view path) const;

    std::filesystem::path m_sourceDirectory;
    std::filesystem::path m_importDirectory;
    std::vector<Source> m_sources;
    std::vector<AssetInfo> m_assets;
    std::unordered_map<AssetId, std::size_t> m_assetIndices;
    std::unordered_map<AssetId, std::size_t> m_sourceIndices;
    std::vector<AssetId> m_changed;
};

} // namespace Spot
