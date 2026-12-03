#pragma once

#include "spot/assets/heightmap.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/core/math/vector.h"
#include "spot/render/terrain_surface.h"
#include "spot/scene/component.h"

#include <memory>

namespace Spot {

// Ground made from a heightmap asset, rather than modeled: its first sample at the entity's world position (rotation
// and scale are not applied), spanning size.x along X and size.z along Z, and rising size.y for samples at their
// highest. DrawScene() draws it with a TerrainSurface, whose levels of detail keep it cheap however large it is; a
// TerrainCollider with the same heightmap and size makes it solid. Heightmaps whose columns and rows less one are
// multiples of TerrainSurface::PatchCells fit its patches exactly.
class Terrain final : public Component {
public:
    AssetRef<Heightmap> heightmap;
    Vector3 size = {256.0f, 32.0f, 256.0f};
    TerrainLook look;
    bool castsShadows = true;
    // See TerrainDesc::detailDistance.
    float detailDistance = TerrainDesc{}.detailDistance;

    // Whether the point, along X and Z, is over the terrain.
    bool Contains(Vector3 position) const;
    // The ground's height in the world under the point, along X and Z, as drawn and collided with; past the edges, the
    // nearest edge's. Without a heightmap, the entity's height.
    float GetHeight(Vector3 position) const;
    // The ground's normal there.
    Vector3 GetNormal(Vector3 position) const;
    // The layer of its look covering most of the ground there, as drawn: 0, 1 or 2, so that what the ground is made of
    // there, as for its sounds, can follow what it looks like.
    std::size_t GetLayer(Vector3 position) const;
    // How dry and how bare its first layer is there, each from 0 to 1, as drawn (see TerrainVariation), so what grows
    // on it can follow the ground.
    Vector2 GetVariation(Vector3 position) const;

    // The surface drawing it, made again when its heightmap, placement, size or detail changed; null without a valid
    // heightmap.
    TerrainSurface* GetSurface();

protected:
    void Serialize(Archive& archive) override;

private:
    Vector2 ToGrid(Vector3 position) const;

    std::shared_ptr<TerrainSurface> m_surface;
};

} // namespace Spot
