#pragma once

#include "spot/assets/alpha_mode.h"
#include "spot/core/ids/asset_id.h"
#include "spot/core/math/color.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Spot {

class Archive;

// What a .material file holds: a Material whose textures are referred to by their asset ids. The asset manager loads
// these as Material.
struct MaterialSource {
    Color baseColor = Color::White;
    AssetId baseColorTexture = {};
    float metallic = 0.0f;
    float roughness = 1.0f;
    AssetId metallicRoughnessTexture = {};
    AssetId normalTexture = {};
    float normalScale = 1.0f;
    AssetId occlusionTexture = {};
    float occlusionStrength = 1.0f;
    Color emissive = Color::Black;
    AssetId emissiveTexture = {};
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    // Light through thin double-sided surfaces, as backlit leaves; a clear lacquer layer and its roughness, as
    // car paint; a finer world-projected normal-map sample for close terrain; and a slow world-space albedo
    // variation breaking tiled textures' repetition. See Material.
    float transmission = 0.0f;
    float clearcoat = 0.0f;
    float clearcoatRoughness = 0.0f;
    float detailNormalScale = 0.0f;
    float detailNormalSize = 0.0f;
    float macroVariation = 0.0f;
    // How much the inside of a crown is kept from the light around; see Material.
    float crownOcclusion = 0.0f;
    float worldTextureSize = 0.0f;
    bool nearestFiltering = false;
    // A transparent material drawn over the surface it lies on, as paint is; see Material.
    bool decal = false;

    void Serialize(Archive& archive);

    std::string SaveToString() const;
    bool SaveToFile(const std::filesystem::path& path) const;
    // Return nothing, after logging why, when the text is not a JSON object. Materials saved before PBR, with specular
    // and shininess, get the roughness that gives their highlights about the same size.
    static std::optional<MaterialSource> LoadFromString(std::string_view text);
    static std::optional<MaterialSource> LoadFromFile(const std::filesystem::path& path);
};

} // namespace Spot
