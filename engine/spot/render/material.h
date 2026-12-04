#pragma once

#include "spot/assets/alpha_mode.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/core/math/color.h"

namespace Spot {

class Texture;
class Archive;

// How Renderer3D shades a mesh: metallic-roughness PBR, as glTF defines it. Textures are optional; each multiplies
// the value it goes with. Color textures (base color and emissive) are sRGB, and the others hold data, so they are
// imported with their texture's sRGB setting off.
struct Material {
    // The color of the surface: what it scatters for dielectrics, and what it reflects for metals.
    Color baseColor = Color::White;
    AssetRef<Texture> baseColorTexture = {};
    // 0 for dielectrics (wood, plastic, stone), 1 for metals; in between only where the two blend, such as at the
    // edge of rust.
    float metallic = 0.0f;
    // From 0 for a mirror to 1 for a matte surface, whose highlights spread over its whole lit side. Matte by default,
    // as in glTF.
    float roughness = 1.0f;
    // Roughness in its green channel and metallic in its blue one, as glTF packs them.
    AssetRef<Texture> metallicRoughnessTexture = {};
    // A tangent-space normal map, as glTF and MikkTSpace bake them (+Y toward the texture's top); without one, the
    // surface follows the mesh's normals.
    AssetRef<Texture> normalTexture = {};
    // How strongly the normal map tilts the surface: 0 flattens it, above 1 exaggerates it.
    float normalScale = 1.0f;
    // How much ambient light reaches each point, in its red channel, darkening creases.
    AssetRef<Texture> occlusionTexture = {};
    // How much the occlusion map darkens, from 0 (not at all) to 1.
    float occlusionStrength = 1.0f;
    // Light the surface gives off itself, added to what lights it, as screens and lamps do. Linear; above 1, it glows
    // through bloom. It lights nothing else.
    Color emissive = Color::Black;
    AssetRef<Texture> emissiveTexture = {};
    AlphaMode alphaMode = AlphaMode::Opaque;
    // The alpha below which cutout pixels are not drawn.
    float alphaCutoff = 0.5f;
    // Draws back faces too, for thin surfaces such as leaves or cloth.
    bool doubleSided = false;
    // Positive values split diffuse light between reflection (1 - transmission) and transmission to the back of
    // thin double-sided sheets. Zero preserves legacy double-sided shading. Useful for leaves backlit by the sun.
    float transmission = 0.0f;
    // A clear lacquer layer over the surface, from 0 for none to 1 for a full coat: it adds sharp untinted
    // reflections and dims the layer under it, as car paint does.
    float clearcoat = 0.0f;
    // The coat's roughness, from 0 for a mirror finish to 1 for a matte one.
    float clearcoatRoughness = 0.0f;
    // How strongly a second, finer sample of the normal map tilts the surface: detail for close views of
    // world-projected textures such as terrain, fading out with distance.
    float detailNormalScale = 0.0f;
    // How many world units one repeat of the detail normal sample covers; when 0, a quarter of the base
    // worldTextureSize, which needs to be positive for the detail sample to exist.
    float detailNormalSize = 0.0f;
    // How much a slow world-space variation of the albedo breaks the repetition of tiled textures, from 0 for
    // none to 1 for a strong shift.
    float macroVariation = 0.0f;
    // How much light from all around is kept from the inside of what the mesh makes, as a tree's crown or a bush,
    // from 0 for none to 1: it darkens the more the nearer a point is to the middle of the mesh's bounds, as the
    // leaves around it take the light, so a crown shades as the mass it is rather than as its cards.
    float crownOcclusion = 0.0f;
    // When positive, the textures are projected onto the surface from world space instead of following the mesh's
    // UVs, repeating every this many units, so they keep their size however the mesh is scaled. Suits
    // BuiltInAssets::GridTexture on level blocks.
    float worldTextureSize = 0.0f;
    // Samples exact texels for pixel art, overriding the renderer's default filtering in all passes.
    bool nearestFiltering = false;
    // Lies on another surface, as paint, a stain or a decal does: a transparent material drawn over the surface
    // under it, pulled toward the viewer by the depth format's smallest steps so the two never fight at any
    // distance, however close their planes. Ignored for opaque and cutout materials.
    bool decal = false;

    void Serialize(Archive& archive);
    friend bool operator==(const Material&, const Material&) = default;
};

} // namespace Spot
