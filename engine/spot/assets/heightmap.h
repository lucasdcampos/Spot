#pragma once

#include "spot/core/math/vector.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Spot {

class AssetManager;

namespace Detail {
class BinaryWriter;
}

// Heights on a grid, as a terrain's: columns along X and rows along Z, each sample from 0 at the lowest to 1 at the
// highest, kept as 16 bits. What size and height they take in the world is the terrain's to say. Heightmap assets are
// imported from .r16 files: square grids of little-endian 16-bit samples, row after row, as terrain tools export them.
struct Heightmap {
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;
    std::vector<std::uint16_t> samples;

    // A grid of at least two samples along each side, holding every one.
    bool IsValid() const;
    // The sample at the column and row, clamped to the grid, from 0 to 1.
    float GetSample(std::int64_t column, std::int64_t row) const;
    // The height between samples, from 0 to 1, at a point given from (0, 0) at the first sample to (1, 1) at the last,
    // interpolated across each cell's two triangles as terrains draw and collide with it: split from its first corner
    // to the opposite one.
    float Sample(Vector2 at) const;
    // The surface's normal at a point given as for Sample(), for a grid spanning size in the world along X and Z and
    // heightScale up from 0 to 1.
    Vector3 SampleNormal(Vector2 at, Vector2 size, float heightScale) const;

    // A square grid from .r16 bytes; nothing when they are not one.
    static std::optional<Heightmap> FromR16(std::span<const std::byte> bytes);
};

namespace Detail {
void Encode(BinaryWriter& writer, const Heightmap& heightmap);
std::optional<Heightmap> DecodeHeightmap(std::span<const std::byte> data);
} // namespace Detail

// Lets the asset manager load heightmap assets, which physics needs as much as drawing, so with or without graphics.
void RegisterHeightmapAssets(AssetManager& assets);

} // namespace Spot
