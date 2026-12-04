#include "spot/scene/rendering/terrain.h"

#include "spot/assets/asset_archive.h"
#include "spot/core/io/archive.h"
#include "spot/scene/entity.h"

#include <cmath>
#include <string_view>

namespace Spot {

namespace {

// Names stay literals: archives keep them past the call. A layer without normal names has no normal map.
struct LayerNames {
    std::string_view baseColor;
    std::string_view normal;
    std::string_view tint;
    std::string_view tileSize;
    std::string_view roughness;
    std::string_view normalScale;
};

constexpr LayerNames Layer0Names{"layer0BaseColor", "layer0Normal",    "layer0Tint",
                                 "layer0TileSize",  "layer0Roughness", "layer0NormalScale"};
constexpr LayerNames Layer1Names{"layer1BaseColor", "layer1Normal",    "layer1Tint",
                                 "layer1TileSize",  "layer1Roughness", "layer1NormalScale"};
constexpr LayerNames Layer2Names{"layer2BaseColor", {}, "layer2Tint", "layer2TileSize", "layer2Roughness", {}};

void SerializeLayer(Archive& archive, const LayerNames& names, TerrainLayer& layer) {
    archive.Field(names.baseColor, layer.baseColor);
    if (!names.normal.empty()) {
        archive.Field(names.normal, layer.normal, {.tooltip = "Tangent-space, X and Y in red and green"});
    }
    archive.Field(names.tint, layer.tint);
    archive.Field(names.tileSize, layer.tileSize,
                  {.min = 0.01f, .max = 1000.0f, .speed = 0.05f, .tooltip = "Meters the textures take to repeat"});
    archive.Field(names.roughness, layer.roughness, {.min = 0.0f, .max = 1.0f, .speed = 0.01f});
    if (!names.normalScale.empty()) {
        archive.Field(names.normalScale, layer.normalScale, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    }
}

} // namespace

Vector2 Terrain::ToGrid(Vector3 position) const {
    const Vector3 origin = GetEntity().GetTransform().GetWorldPosition();
    return {size.x != 0.0f ? (position.x - origin.x) / size.x : 0.0f,
            size.z != 0.0f ? (position.z - origin.z) / size.z : 0.0f};
}

bool Terrain::Contains(Vector3 position) const {
    const Vector2 at = ToGrid(position);
    return at.x >= 0.0f && at.x <= 1.0f && at.y >= 0.0f && at.y <= 1.0f;
}

float Terrain::GetHeight(Vector3 position) const {
    const float base = GetEntity().GetTransform().GetWorldPosition().y;
    const Heightmap* heights = heightmap.Get();
    return heights && heights->IsValid() ? base + heights->Sample(ToGrid(position)) * size.y : base;
}

Vector3 Terrain::GetNormal(Vector3 position) const {
    const Heightmap* heights = heightmap.Get();
    return heights && heights->IsValid() ? heights->SampleNormal(ToGrid(position), {size.x, size.z}, size.y)
                                         : Vector3{0.0f, 1.0f, 0.0f};
}

std::size_t Terrain::GetLayer(Vector3 position) const {
    return look.GetLayerAt(GetNormal(position), GetHeight(position));
}

Vector2 Terrain::GetVariation(Vector3 position) const {
    return look.variation.Sample({position.x, position.z});
}

TerrainSurface* Terrain::GetSurface() {
    const Heightmap* heights = heightmap.Get();
    if (!heights || !heights->IsValid() || size.x <= 0.0f || size.z <= 0.0f) {
        m_surface.reset();
        return nullptr;
    }
    const Vector3 position = GetEntity().GetTransform().GetWorldPosition();
    if (m_surface) {
        const TerrainDesc& desc = m_surface->GetDesc();
        if (desc.heightmap.get() != heights || desc.position != position || desc.size != size ||
            desc.detailDistance != detailDistance) {
            m_surface.reset();
        }
    }
    if (!m_surface) {
        m_surface = std::make_shared<TerrainSurface>(TerrainDesc{.heightmap = heightmap.GetShared(),
                                                                 .position = position,
                                                                 .size = size,
                                                                 .look = look,
                                                                 .castsShadows = castsShadows,
                                                                 .detailDistance = detailDistance});
    }
    m_surface->SetLook(look);
    m_surface->SetCastsShadows(castsShadows);
    return m_surface.get();
}

void Terrain::Serialize(Archive& archive) {
    archive.Field("heightmap", heightmap, {.tooltip = "Its heights, a square .r16 grid of 16-bit samples"});
    archive.Field("size", size,
                  {.min = 0.0f,
                   .max = 100000.0f,
                   .speed = 0.5f,
                   .tooltip = "Meters along X and Z from the entity, and up for the highest samples"});
    archive.Field("castsShadows", castsShadows);
    archive.Field("detailDistance", detailDistance,
                  {.min = 1.0f,
                   .max = 16.0f,
                   .speed = 0.05f,
                   .tooltip = "How far each level of detail reaches, in its patches; more keeps detail farther"});
    SerializeLayer(archive, Layer0Names, look.layers[0]);
    SerializeLayer(archive, Layer1Names, look.layers[1]);
    SerializeLayer(archive, Layer2Names, look.layers[2]);
    archive.Field("slopeStart", look.slopeStart,
                  {.min = 0.0f, .max = 90.0f, .speed = 0.1f, .tooltip = "Degrees from which the second layer covers"});
    archive.Field("slopeEnd", look.slopeEnd,
                  {.min = 0.0f, .max = 90.0f, .speed = 0.1f, .tooltip = "Degrees past which it covers wholly"});
    archive.Field("lowHeight", look.lowHeight,
                  {.min = -1.0e6f, .max = 1.0e6f, .speed = 0.1f, .tooltip = "The third layer covers what is below"});
    archive.Field("lowBlend", look.lowBlend, {.min = 0.001f, .max = 1000.0f, .speed = 0.05f});
    archive.Field("blendSharpness", look.blendSharpness,
                  {.min = 0.0f,
                   .max = 1.0f,
                   .speed = 0.01f,
                   .tooltip = "How closely layers meet along their textures' detail rather than blending evenly"});
    TerrainVariation& variation = look.variation;
    archive.Field("patchSize", variation.patchSize,
                  {.min = 1.0f, .max = 1000.0f, .speed = 0.1f, .tooltip = "About how wide dry and bare patches are"});
    archive.Field("dryness", variation.dryness,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How much of the first layer is dry"});
    archive.Field("dryColor", variation.dryColor);
    archive.Field("bareness", variation.bareness,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How much bare ground shows through it"});
    archive.Field("bareColor", variation.bareColor);
    archive.Field("macroVariation", variation.macroVariation,
                  {.min = 0.0f,
                   .max = 1.0f,
                   .speed = 0.01f,
                   .tooltip = "How much the ground's brightness drifts beyond its textures' repeats"});
    archive.Field("variationSeed", variation.seed);
    if (archive.IsLoading()) {
        m_surface.reset();
    }
}

} // namespace Spot
