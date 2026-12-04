#include "spot/assets/heightmap.h"

#include "spot/assets/asset_file.h"
#include "spot/assets/asset_manager.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace Spot {

namespace {

// Past these, a grid would take more memory than a terrain reasonably needs, and is more likely a file of another kind.
constexpr std::uint32_t MaxSide = 16385;

} // namespace

bool Heightmap::IsValid() const {
    return columns >= 2 && rows >= 2 && columns <= MaxSide && rows <= MaxSide &&
           samples.size() == static_cast<std::size_t>(columns) * rows;
}

float Heightmap::GetSample(std::int64_t column, std::int64_t row) const {
    const auto x =
        static_cast<std::size_t>(std::clamp<std::int64_t>(column, 0, static_cast<std::int64_t>(columns) - 1));
    const auto z = static_cast<std::size_t>(std::clamp<std::int64_t>(row, 0, static_cast<std::int64_t>(rows) - 1));
    return static_cast<float>(samples[z * columns + x]) / 65535.0f;
}

float Heightmap::Sample(Vector2 at) const {
    if (!IsValid()) {
        return 0.0f;
    }
    const float x = std::clamp(at.x, 0.0f, 1.0f) * static_cast<float>(columns - 1);
    const float z = std::clamp(at.y, 0.0f, 1.0f) * static_cast<float>(rows - 1);
    const auto column = std::min(static_cast<std::int64_t>(x), static_cast<std::int64_t>(columns) - 2);
    const auto row = std::min(static_cast<std::int64_t>(z), static_cast<std::int64_t>(rows) - 2);
    const float fx = x - static_cast<float>(column);
    const float fz = z - static_cast<float>(row);
    const float h00 = GetSample(column, row);
    const float h11 = GetSample(column + 1, row + 1);
    if (fz >= fx) {
        const float h01 = GetSample(column, row + 1);
        return h00 + fz * (h01 - h00) + fx * (h11 - h01);
    }
    const float h10 = GetSample(column + 1, row);
    return h00 + fz * (h11 - h10) + fx * (h10 - h00);
}

Vector3 Heightmap::SampleNormal(Vector2 at, Vector2 size, float heightScale) const {
    if (!IsValid()) {
        return {0.0f, 1.0f, 0.0f};
    }
    // Central differences a sample apart, which smooths the facets of single triangles as lighting wants.
    const float stepX = 1.0f / static_cast<float>(columns - 1);
    const float stepZ = 1.0f / static_cast<float>(rows - 1);
    const float dx = (Sample({at.x + stepX, at.y}) - Sample({at.x - stepX, at.y})) * heightScale;
    const float dz = (Sample({at.x, at.y + stepZ}) - Sample({at.x, at.y - stepZ})) * heightScale;
    const float spanX = 2.0f * stepX * size.x;
    const float spanZ = 2.0f * stepZ * size.y;
    return Normalize(Vector3{-dx * spanZ, spanX * spanZ, -dz * spanX});
}

std::optional<Heightmap> Heightmap::FromR16(std::span<const std::byte> bytes) {
    if (bytes.size() % 2 != 0) {
        return std::nullopt;
    }
    const std::size_t count = bytes.size() / 2;
    const auto side = static_cast<std::uint32_t>(std::llround(std::sqrt(static_cast<double>(count))));
    if (static_cast<std::size_t>(side) * side != count) {
        return std::nullopt;
    }
    Heightmap heightmap{.columns = side, .rows = side, .samples = std::vector<std::uint16_t>(count)};
    for (std::size_t i = 0; i < count; ++i) {
        heightmap.samples[i] = static_cast<std::uint16_t>(std::to_integer<unsigned>(bytes[i * 2]) |
                                                          std::to_integer<unsigned>(bytes[i * 2 + 1]) << 8);
    }
    return heightmap.IsValid() ? std::optional(std::move(heightmap)) : std::nullopt;
}

namespace Detail {

void Encode(BinaryWriter& writer, const Heightmap& heightmap) {
    writer.Write(heightmap.columns);
    writer.Write(heightmap.rows);
    writer.WriteBytes(std::as_bytes(std::span(heightmap.samples)));
}

std::optional<Heightmap> DecodeHeightmap(std::span<const std::byte> data) {
    BinaryReader reader(data);
    Heightmap heightmap;
    heightmap.columns = reader.Read<std::uint32_t>();
    heightmap.rows = reader.Read<std::uint32_t>();
    if (!reader.IsValid() || heightmap.columns > MaxSide || heightmap.rows > MaxSide) {
        return std::nullopt;
    }
    heightmap.samples.resize(static_cast<std::size_t>(heightmap.columns) * heightmap.rows);
    reader.ReadBytes(std::as_writable_bytes(std::span(heightmap.samples)));
    if (!reader.IsValid() || !reader.IsAtEnd() || !heightmap.IsValid()) {
        return std::nullopt;
    }
    return heightmap;
}

} // namespace Detail

void RegisterHeightmapAssets(AssetManager& assets) {
    assets.RegisterLoader(AssetType::Heightmap,
                          MakeAssetLoader<Heightmap>(
                              [](AssetId, std::span<const std::byte> data) { return Detail::DecodeHeightmap(data); },
                              [](AssetManager&, AssetId, Heightmap& heightmap) -> std::shared_ptr<const void> {
                                  return std::make_shared<const Heightmap>(std::move(heightmap));
                              }));
}

} // namespace Spot
