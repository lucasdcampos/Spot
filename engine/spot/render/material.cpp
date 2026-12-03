#include "spot/render/material.h"

#include "spot/assets/asset_archive.h"
#include "spot/core/io/archive.h"

#include <array>
#include <string_view>

namespace Spot {

void Material::Serialize(Archive& archive) {
    static constexpr std::array<std::string_view, 3> Modes = {"Opaque", "Cutout", "Transparent"};
    archive.Field("baseColor", baseColor);
    archive.Field("baseColorTexture", baseColorTexture);
    archive.Field("metallic", metallic, {.min = 0.0f, .max = 1.0f});
    archive.Field("roughness", roughness, {.min = 0.0f, .max = 1.0f});
    archive.Field("metallicRoughnessTexture", metallicRoughnessTexture);
    archive.Field("normalTexture", normalTexture);
    archive.Field("normalScale", normalScale, {.min = 0.0f, .max = 10.0f});
    archive.Field("occlusionTexture", occlusionTexture);
    archive.Field("occlusionStrength", occlusionStrength, {.min = 0.0f, .max = 1.0f});
    archive.Field("emissive", emissive, {.hdr = true});
    archive.Field("emissiveTexture", emissiveTexture);
    archive.Field("alphaMode", alphaMode, {.enumNames = Modes});
    archive.Field("alphaCutoff", alphaCutoff, {.min = 0.0f, .max = 1.0f});
    archive.Field("doubleSided", doubleSided);
    archive.Field("transmission", transmission, {.min = 0.0f, .max = 1.0f});
    archive.Field("clearcoat", clearcoat, {.min = 0.0f, .max = 1.0f});
    archive.Field("clearcoatRoughness", clearcoatRoughness, {.min = 0.0f, .max = 1.0f});
    archive.Field("detailNormalScale", detailNormalScale, {.min = 0.0f, .max = 10.0f});
    archive.Field("detailNormalSize", detailNormalSize, {.min = 0.0f, .max = 1000.0f});
    archive.Field("macroVariation", macroVariation, {.min = 0.0f, .max = 1.0f});
    archive.Field("crownOcclusion", crownOcclusion, {.min = 0.0f, .max = 1.0f});
    archive.Field("worldTextureSize", worldTextureSize, {.min = 0.0f, .max = 1000.0f});
    archive.Field("nearestFiltering", nearestFiltering);
    archive.Field("decal", decal);
}

} // namespace Spot
