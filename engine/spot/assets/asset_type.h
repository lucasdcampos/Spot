#pragma once

#include "spot/core/ids/asset_type.h"

#include <filesystem>
#include <optional>
#include <string_view>

namespace Spot {

// The name used in .meta and manifest files, such as "Texture".
std::string_view GetAssetTypeName(AssetType type);
std::optional<AssetType> ParseAssetType(std::string_view name);

// The type of asset a source file holds, from its extension, ignoring case:
//   Texture  .png .jpg .jpeg .bmp .tga        Sound  .wav .ogg
//   Model    .gltf .glb .fbx .obj             Font   .ttf .otf
//   Material .material                        Scene  .scene
//   Prefab   .prefab
//   Script   .luau                            Heightmap .r16
// Nothing for files that are not assets, such as .meta files, licenses or a .gltf's buffers.
std::optional<AssetType> GetSourceAssetType(const std::filesystem::path& path);

} // namespace Spot
