#pragma once

#include "spot/assets/alpha_mode.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/core/math/color.h"

namespace Spot {

class Texture;
class Archive;

// Metallic-roughness PBR (glTF convention). Base color and emissive textures are sRGB; data textures are linear.
struct Material {
    Color baseColor = Color::White;
    AssetRef<Texture> baseColorTexture = {};
    float metallic = 0.0f;
    float roughness = 1.0f;
    // Green = roughness, blue = metallic.
    AssetRef<Texture> metallicRoughnessTexture = {};
    // Tangent-space normal map (+Y up, MikkTSpace/glTF).
    AssetRef<Texture> normalTexture = {};
    float normalScale = 1.0f;
    // Red channel = ambient occlusion.
    AssetRef<Texture> occlusionTexture = {};
    float occlusionStrength = 1.0f;
    // Linear emissive; values > 1 trigger bloom.
    Color emissive = Color::Black;
    AssetRef<Texture> emissiveTexture = {};
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    // Splits diffuse light between reflection and backlit transmission on thin double-sided surfaces.
    float transmission = 0.0f;
    float clearcoat = 0.0f;
    float clearcoatRoughness = 0.0f;
    float detailNormalScale = 0.0f;
    // World units per detail repeat; 0 defaults to worldTextureSize / 4 (requires worldTextureSize > 0).
    float detailNormalSize = 0.0f;
    float macroVariation = 0.0f;
    // Darkens ambient light toward the center of the mesh bounds (for foliage crowns).
    float crownOcclusion = 0.0f;
    // When > 0, projects textures in world space repeating every N units instead of using mesh UVs.
    float worldTextureSize = 0.0f;
    bool nearestFiltering = false;
    // Transparent-only: applies depth bias toward the camera to prevent z-fighting on coplanar surfaces.
    bool decal = false;

    void Serialize(Archive& archive);
    friend bool operator==(const Material&, const Material&) = default;
};

} // namespace Spot
